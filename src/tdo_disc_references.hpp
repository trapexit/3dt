#pragma once

#include "tdo_disc_ids.hpp"
#include "tdo_romtag.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

namespace TDO
{
  using DiscDigest = std::array<std::uint8_t,16>;

  // References are admitted only after a local image reproduces an authoritative
  // raw-track checksum. data_md5 hashes every normalized 2048-byte sector payload;
  // romtag_md5 hashes varying ROMTag fields in on-disc order: four bytes
  // (type, version, revision, type_specific) and three big-endian words
  // (offset, size, reserved3[0]). Invariant wire fields are not saved.
  struct DiscReference
  {
    ID id;
    std::uint64_t data_size;
    DiscDigest data_md5;
    DiscDigest romtag_md5;
    const char *redump_raw_md5;
  };

  extern const DiscReference disc_references[];
  extern const std::size_t disc_references_count;

  DiscDigest disc_romtag_digest(const ROMTagVec &romtags_);
  std::optional<std::uint64_t> disc_normalized_size(DevStream &stream_);
  DiscDigest disc_content_digest(DevStream &stream_, std::uint64_t data_size_);
}
