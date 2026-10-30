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

#pragma once

#include "error.hpp"
#include "tdo_disc_ids.hpp"
#include "tdo_disc_label.hpp"
#include "tdo_disc_references.hpp"
#include "tdo_filesystem_stats.hpp"

#include <iostream>
#include <optional>

namespace TDO
{
  class DiscIdentifier
  {
  public:
    DiscIdentifier();

  public:
    void identify(std::iostream &ios_);

  public:
    std::string disc_image_ext;
    TDO::DiscLabel label{};
    TDO::FilesystemStats fsstats;
    TDO::DiscDigest romtag_md5{};
    std::optional<std::uint64_t> normalized_data_size;
    std::optional<TDO::DiscDigest> content_md5;
    bool reference_metadata_match = false;
    TDO::IDVec verified_matches;
    TDO::IDVec full_matches;
    TDO::IDVec partial_matches;
  };
}
