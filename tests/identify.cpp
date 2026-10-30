#include "tdo_disc_identifier.hpp"
#include "tdo_disc_references.hpp"

#include <algorithm>
#include <cstring>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>

// Isolated catalog fixtures exercise the real parser and matcher, not local ROMs.
extern "C"
{
  extern const tdoid_t TDOID_LIST[] =
    {
      {"Legacy A","SYNTHETIC",0x12345678,4,0xABCDEF01,1,16},
      {"Legacy B","SYNTHETIC",0x12345678,4,0xABCDEF01,1,16},
      {"Unqualified","SYNTHETIC",0x12345679,4,0xABCDEF02,1,20},
      {nullptr,nullptr,0,0,0,0,0}
    };
  const tdoid_t *TDOID_LIST_END = &TDOID_LIST[3];
}

namespace TDO
{
  const DiscReference disc_references[] =
    {
      {{"Verified A","SYNTHETIC",0x12345678,4,0xABCDEF01,1,16},8192,
       {0xAF,0xD9,0xF8,0x05,0xEC,0x69,0x66,0xF5,0x4A,0xE5,0xE2,0xAA,0x67,0x86,0x6F,0x96},
       {0x6A,0x39,0x63,0xEF,0x61,0x8D,0x61,0x59,0xFE,0x3D,0xF8,0x1F,0x20,0xA1,0x4E,0x5B},
       nullptr},
      {{"Verified B","SYNTHETIC",0x12345678,4,0xABCDEF01,1,16},8192,
       {0xA9,0x57,0xD7,0x3B,0xF6,0x82,0x2E,0x71,0x2B,0x8E,0x5D,0x29,0x23,0xEC,0x96,0x7B},
       {0x6A,0x39,0x63,0xEF,0x61,0x8D,0x61,0x59,0xFE,0x3D,0xF8,0x1F,0x20,0xA1,0x4E,0x5B},
       nullptr}
    };
  const std::size_t disc_references_count = 2;
}

static
void
require(bool condition_, const char *message_)
{
  if(!condition_)
    throw std::runtime_error(message_);
}

static
void
put_u32(std::string &image_, std::size_t offset_, std::uint32_t value_)
{
  for(std::size_t i = 0; i < 4; ++i)
    image_[offset_ + i] = static_cast<char>(value_ >> ((3 - i) * 8));
}

static
std::string
image(char payload_ = 'A')
{
  std::string bytes(8192,'\0');
  bytes[0] = 1;
  std::fill(bytes.begin() + 1,bytes.begin() + 6,90);
  bytes[6] = 1;
  bytes.replace(40,9,"SYNTHETIC");
  put_u32(bytes,72,0x12345678);
  put_u32(bytes,76,2048);
  put_u32(bytes,80,4);
  put_u32(bytes,84,0xABCDEF01);
  put_u32(bytes,88,1);
  put_u32(bytes,92,2048);
  put_u32(bytes,100,2);
  const unsigned char tag_prefix[] = {15,7,2,3,4,5,6,7};
  std::memcpy(&bytes[2048],tag_prefix,sizeof(tag_prefix));
  put_u32(bytes,2056,2);
  put_u32(bytes,2060,16);
  put_u32(bytes,2064,0x11223344);
  put_u32(bytes,2068,0x55667788);
  put_u32(bytes,2072,0x99AABBCC);
  put_u32(bytes,2076,0xDDEEFF00);
  put_u32(bytes,4096,0xFFFFFFFF);
  put_u32(bytes,4100,0xFFFFFFFF);
  put_u32(bytes,4108,92);
  put_u32(bytes,4112,20);
  put_u32(bytes,4116,0x80000002);
  put_u32(bytes,4120,0x12345679);
  put_u32(bytes,4124,0x64617461);
  put_u32(bytes,4128,2048);
  put_u32(bytes,4132,16);
  put_u32(bytes,4136,1);
  bytes.replace(4148,9,"probe.bin");
  put_u32(bytes,4184,3);
  std::fill(bytes.begin() + 6144,bytes.begin() + 6160,payload_);
  return bytes;
}

static
std::string
raw_image(const std::string &cooked_)
{
  std::string raw;
  for(std::size_t offset = 0; offset < cooked_.size(); offset += 2048)
    {
      std::string sector(2352,static_cast<char>(0xEE));
      sector[0] = 0;
      std::fill(sector.begin() + 1,sector.begin() + 11,static_cast<char>(0xFF));
      sector[11] = 0;
      sector[12] = 0;
      sector[13] = 2;
      sector[14] = static_cast<char>(offset / 2048);
      sector[15] = 1;
      sector.replace(16,2048,cooked_,offset,2048);
      raw += sector;
    }
  return raw;
}

static
void
identify(TDO::DiscIdentifier &identifier_, const std::string &bytes_)
{
  std::stringstream stream(bytes_,std::ios::in | std::ios::out | std::ios::binary);
  identifier_.identify(stream);
}

static
void
expect_verified(const TDO::DiscIdentifier &identifier_, const char *name_)
{
  require(identifier_.verified_matches.size() == 1,"verified candidate is not unique");
  require(std::strcmp(identifier_.verified_matches.front()->name,name_) == 0,
          "wrong content variant was identified");
  require(identifier_.full_matches.empty(),"contradictory legacy full matches survive");
}

static
void
expect_unverified(const TDO::DiscIdentifier &identifier_)
{
  require(identifier_.verified_matches.empty(),"unknown content inherited a verified identity");
  require(identifier_.full_matches.empty(),"qualified mismatch retained a legacy full match");
  require(identifier_.partial_matches.size() == 2,"qualified mismatch lost its tentative candidates");
}

int
main()
{
  try
    {
      TDO::DiscIdentifier identifier;
      const std::string original = image();
      identify(identifier,original);
      expect_verified(identifier,"Verified A");
      const auto original_tag_digest = identifier.romtag_md5;
      identify(identifier,image('B'));
      expect_verified(identifier,"Verified B");
      identify(identifier,image('C'));
      expect_unverified(identifier);

      // Changes to omitted invariant fields still fail the complete content check.
      for(const std::size_t offset : {2048U,2052U,2054U,2055U,2064U,2068U,2072U,2076U})
        {
          std::string altered = original;
          altered[offset] ^= 1;
          identify(identifier,altered);
          expect_unverified(identifier);
          if(offset == 2064)
            {
              require(identifier.romtag_md5 != original_tag_digest,
                      "varying reserved3[0] was omitted from metadata");
              require(!identifier.content_md5,"varying metadata mismatch needlessly hashed content");
            }
          else
            {
              require(identifier.romtag_md5 == original_tag_digest,
                      "invariant wire fields were saved in metadata");
              require(identifier.content_md5.has_value(),
                      "omitted wire fields escaped the complete content check");
            }
        }

      std::string raw = raw_image(original);
      identify(identifier,raw);
      expect_verified(identifier,"Verified A");
      raw[12] = 1;
      raw[2064] ^= 1;
      identify(identifier,raw);
      expect_verified(identifier,"Verified A");

      identify(identifier,original + std::string(2048,'\0'));
      expect_unverified(identifier);
      for(const std::string &truncated : {original.substr(0,original.size() - 1),
                                         raw.substr(0,raw.size() - 1)})
        {
          bool rejected = false;
          try
            { identify(identifier,truncated); }
          catch(const std::exception&)
            { rejected = true; }
          require(rejected,"partial sector was silently fingerprinted");
          require(identifier.verified_matches.empty(),"failed reuse retained a stale verified match");
        }

      std::string fallback = original;
      put_u32(fallback,72,0x12345679);
      put_u32(fallback,84,0xABCDEF02);
      put_u32(fallback,4132,20);
      identify(identifier,fallback);
      require(identifier.verified_matches.empty(),"unqualified metadata was marked verified");
      require(identifier.full_matches.size() == 1,"unqualified metadata fallback changed");
      require(std::strcmp(identifier.full_matches.front()->name,"Unqualified") == 0,
              "unqualified metadata selected the wrong identity");
      require(identifier.fsstats.total_data_size == 20,
              "ROMTag payload size replaced the original identification size");
      std::cout << "Identification regressions passed: content variants, variable ROMTag metadata, "
                   "ISO/BIN normalization, trailing sectors, truncation, reuse, metadata fallback\n";
    }
  catch(const std::exception &error)
    {
      std::cerr << error.what() << '\n';
      return 1;
    }
  return 0;
}
