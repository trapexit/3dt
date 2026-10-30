#include "tdo_disc_references.hpp"

#include "md5.h"
#include "tdo_dev_stream.hpp"

#include <algorithm>
#include <array>

namespace TDO
{
  DiscDigest
  disc_romtag_digest(const ROMTagVec &romtags_)
  {
    md5_ctx_t ctx;
    DiscDigest digest;

    // MD5 is a nonadversarial catalog key, not an authenticity guarantee.
    md5_init(&ctx);
    for(const auto &tag : romtags_)
      {
        // Save only fields that varied across the captured image collection.
        // The content digest still covers every byte of the original ROMTags.
        std::array<std::uint8_t,16> bytes = {
          tag.type,tag.version,tag.revision,tag.type_specific
        };
        const std::array<std::uint32_t,3> words = {
          tag.offset,tag.size,tag.reserved3[0]
        };
        for(std::size_t i = 0; i < words.size(); i++)
          for(std::size_t j = 0; j < 4; j++)
            bytes[4 + (i * 4) + j] =
              static_cast<std::uint8_t>(words[i] >> ((3 - j) * 8));
        md5_update(&ctx,bytes.data(),bytes.size());
      }

    md5_finalize(&ctx,digest.data());
    return digest;
  }

  std::optional<std::uint64_t>
  disc_normalized_size(DevStream &stream_)
  {
    const auto block_size = stream_.device_block_size();
    const auto header = stream_.device_block_header();
    const auto footer = stream_.device_block_footer();

    if((stream_.device_block_data_size() != 2048) ||
       !(((block_size == 2048) && (header == 0) && (footer == 0)) ||
         ((block_size == 2352) && (header == 16) && (footer == 288))))
      return std::nullopt;

    auto &ios = stream_.iostream();
    const auto saved_pos = stream_.file_tell();
    ios.seekg(0,std::ios::end);
    if(!ios.good())
      throw Error("stream seek to end failed while fingerprinting");
    const auto physical_size = stream_.file_tell();
    ios.seekg(saved_pos);
    if(!ios.good())
      throw Error("stream seek failed while fingerprinting");

    const auto bytes = static_cast<std::uint64_t>(physical_size);
    const auto start = stream_.data_start_offset();
    if((bytes % block_size) != 0)
      throw Error("cannot fingerprint a truncated or partial disc sector");
    const auto normalized_size = (bytes / block_size) * 2048;
    if((start > normalized_size) || ((start % 2048) != 0))
      throw Error("cannot fingerprint an incomplete disc data region");

    return normalized_size - start;
  }

  DiscDigest
  disc_content_digest(DevStream &stream_,
                      std::uint64_t data_size_)
  {
    static constexpr std::size_t SECTORS_PER_CHUNK = 128;
    std::array<char,2352 * SECTORS_PER_CHUNK> bytes;
    md5_ctx_t ctx;
    DiscDigest digest;
    const auto size = disc_normalized_size(stream_);

    if(!size || (*size != data_size_))
      throw Error("disc fingerprint size does not match the complete data region");

    // Cooked images are contiguous: avoid the per-sector read/seek path.
    // Raw images are bulk-read too, but only their 2048-byte payloads are hashed.
    const auto block_size = stream_.device_block_size();
    const auto header = stream_.device_block_header();
    stream_.device_block_seek(stream_.data_start_offset() / 2048);
    if(!stream_.good())
      throw Error("stream seek failed while fingerprinting");

    md5_init(&ctx);
    for(std::uint64_t remaining = data_size_ / 2048; remaining != 0;)
      {
        const auto sectors = std::min<std::uint64_t>(remaining,SECTORS_PER_CHUNK);
        const auto read_size = sectors * block_size;
        stream_.read(bytes.data(),read_size);
        if(header == 0)
          md5_update(&ctx,bytes.data(),read_size);
        else
          for(std::uint64_t i = 0; i < sectors; i++)
            md5_update(&ctx,bytes.data() + (i * block_size) + header,2048);
        remaining -= sectors;
      }

    md5_finalize(&ctx,digest.data());
    return digest;
  }
}
