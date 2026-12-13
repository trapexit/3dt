/*
  ISC License

  Copyright (c) 2025, Antonio SJ Musumeci <trapexit@spawn.link>

  Permission to use, copy, modify, and/or distribute this software for any
  purpose with or without fee is hereby granted, provided that the above
  copyright notice and this permission notice appear in all copies.

  THE SOFTWARE IS PROVIDED "AS IS" AND THE AUTHOR DISCLAIMS ALL WARRANTIES
  WITH REGARD TO THIS SOFTWARE INCLUDING ALL IMPLIED WARRANTIES OF
  MERCHANTABILITY AND FITNESS. IN NO EVENT SHALL THE AUTHOR BE LIABLE FOR
  ANY SPECIAL, DIRECT, INDIRECT, OR CONSEQUENTIAL DAMAGES OR ANY DAMAGES
  WHATSOEVER RESULTING FROM LOSS OF USE, DATA OR PROFITS, WHETHER IN AN
  ACTION OF CONTRACT, NEGLIGENCE OR OTHER TORTIOUS ACTION, ARISING OUT OF
  OR IN CONNECTION WITH THE USE OR PERFORMANCE OF THIS SOFTWARE.
*/

// Diagnostic: for every signed component of a disc image, try each known
// RSA key and report which one reproduces the on-disc signature. This is
// used to discover the key layout of discs (such as the American Laser
// Games arcade titles) whose key assignment is not documented.

#include "subcmd.hpp"

#include "error.hpp"
#include "md5.h"
#include "options.hpp"
#include "tdo_boot_code_crypto.hpp"
#include "tdo_file_stream.hpp"
#include "tdo_romtag.hpp"
#include "tdo_rsa.hpp"

#include "fmt.hpp"
#include "fmt_md5_digest.hpp"
#include "fmt_rsa512_sig.hpp"

#include <cstring>
#include <string>
#include <vector>

namespace
{
  static const char *KEY_NAMES[] = {
    TDO_KEY_3DO,
    TDO_KEY_APP,
    TDO_KEY_ARCADE1,
    TDO_KEY_ARCADE2,
  };
  static
  bool
  sig_matches(const md5_digest_t digest_,
              const rsa512_sig_t sig_,
              const char        *key_)
  {
    rsa512_sig_t computed;

    tdo_rsa_sign(key_,digest_,computed);

    return (std::memcmp(computed,sig_,sizeof(rsa512_sig_t)) == 0);
  }

  template<typename SigArray,typename DigestArray>
  static
  void
  report(const std::string &label_,
         const SigArray    &sig_,
         const DigestArray &digest_)
  {
    std::string matches;
    bool any = false;

    for(const auto *key : KEY_NAMES)
      {
        if(sig_matches(digest_,sig_,key))
          {
            if(any)
              matches += ",";
            matches += key;
            any = true;
          }
      }

    fmt::print(" - {}\n"
               "   - sig:    {}\n"
               "   - md5:    {}\n",
               label_,
               sig_,
               digest_);
    if(any)
      fmt::print("   - matches: {}\n",matches);
    else
      fmt::print("   - matches: <none of the known keys>\n");
  }

  static
  void
  probe_romtag_payload(TDO::DevStream   &stream_,
                       const TDO::ROMTag &rom_tag_,
                       const char        *label_)
  {
    md5_digest_t digest;
    rsa512_sig_t sig;
    std::vector<char> data;

    const u64 first_block = TDO::safe_romtag_payload_range(stream_,
                                                           rom_tag_,
                                                           rom_tag_.size,
                                                           label_);

    stream_.read_data_bytes_from_block(data,first_block,rom_tag_.size);
    if(data.size() < sizeof(rsa512_sig_t))
      return;

    std::memcpy(&sig,&data[data.size() - sizeof(rsa512_sig_t)],sizeof(rsa512_sig_t));
    md5_calc(data.data(),data.size() - sizeof(rsa512_sig_t),digest);

    report(label_,sig,digest);
  }

  static
  void
  probe_boot_code(TDO::DevStream &stream_)
  {
    std::optional<TDO::ROMTag> romtag;
    std::vector<char> data;

    romtag = stream_.romtag(RSA_NEWKNEWNEWGNUBOOT);
    if(!romtag)
      return;
    if(romtag->size < (RSA512_SIG_SIZE * 2))
      return;

    const u64 first_block = TDO::safe_romtag_payload_range(stream_,
                                                           *romtag,
                                                           romtag->size,
                                                           "boot_code");
    const u64 post_cheeze_sig_offset = romtag->size - (RSA512_SIG_SIZE * 2);

    stream_.read_data_bytes_from_block(data,first_block,romtag->size);

    // Inner (post-cheeze) signature. Portfolio's DecryptBlock() decrypts the
    // ENTIRE boot_code, including both signature slots, before verifying. The
    // inner signature therefore lives encrypted on disc at [size-128..size-64]
    // and must be decrypted along with the payload before it can be checked.
    {
      std::vector<char> decrypted(data);
      rsa512_sig_t sig;
      md5_digest_t digest;

      TDO::decrypt_boot_code_range(decrypted.data(),romtag->size);
      std::memcpy(&sig,&decrypted[post_cheeze_sig_offset],sizeof(rsa512_sig_t));
      md5_calc(decrypted.data(),post_cheeze_sig_offset,digest);
      report("boot_code inner (decrypted)",sig,digest);
    }

    // Outer (encrypted) signature.
    {
      const u64 outer_sig_offset = romtag->size - RSA512_SIG_SIZE;
      rsa512_sig_t sig;
      md5_digest_t digest;

      std::memcpy(&sig,&data[outer_sig_offset],sizeof(rsa512_sig_t));
      md5_calc(data.data(),outer_sig_offset,digest);
      report("boot_code outer (encrypted)",sig,digest);
    }
  }

  static
  void
  probe_cross_app(TDO::DevStream &stream_)
  {
    md5_digest_t digest;
    rsa512_sig_t sig;
    std::vector<char> data;
    std::optional<TDO::ROMTag> romtag;

    romtag = stream_.romtag(RSA_NEWKNEWNEWGNUBOOT);
    if(!romtag)
      return;

    stream_.read_data_bytes_from_block(data,
                                       stream_.disc_label_block(),
                                       stream_.disc_label_size_in_bytes());
    stream_.read_data_bytes_from_block(data,
                                       stream_.romtags_block(),
                                       stream_.romtags_size_in_bytes());
    stream_.read_data_bytes_from_block(data,
                                       TDO::safe_romtag_first_data_block(stream_,*romtag,"boot_code"),
                                       romtag->size);

    stream_.data_block_seek(stream_.romtags_block());
    stream_.data_byte_skip(stream_.romtags_size_in_bytes());
    stream_.read((char*)&sig,sizeof(rsa512_sig_t));

    md5_calc(data.data(),data.size(),digest);
    report("DiscLabel + ROMTags + BootCode (cross-app)",sig,digest);
  }
}

void
Subcmd::keys_probe(const Options::KeysProbe &opts_)
{
  bool failed;

  failed = false;
  for(const auto &filepath : opts_.filepaths)
    {
      try
        {
          TDO::FileStream stream;

          stream.open(filepath);

          if(!stream.has_romtags())
            {
              fmt::print(stderr,"3dt: {} does not contain ROMTags\n",filepath);
              failed = true;
              continue;
            }

          fmt::print("{}:\n",filepath);

          for(const auto &rom_tag : stream.romtags())
            {
              switch(rom_tag.type)
                {
                case RSA_OS:
                  probe_romtag_payload(stream,rom_tag,"OS");
                  break;
                case RSA_MISCCODE:
                  probe_romtag_payload(stream,rom_tag,"MISCCODE");
                  break;
                case RSA_OLD_MISCCODE:
                  probe_romtag_payload(stream,rom_tag,"OLD_MISCCODE");
                  break;
                case RSA_APPSPLASH:
                  probe_romtag_payload(stream,rom_tag,"APPSPLASH");
                  break;
                default:
                  break;
                }
            }

          probe_boot_code(stream);
          probe_cross_app(stream);
        }
      catch(const std::exception &e)
        {
          fmt::print(stderr,"3dt: {} - {}\n",e.what(),filepath);
          failed = true;
        }
    }

  if(failed)
    throw Error("keys-probe failed");
}