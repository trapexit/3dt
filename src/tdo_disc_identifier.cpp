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

#include "tdo_disc_identifier.hpp"

#include "tdo_dev_stream.hpp"

#include <algorithm>
#include <array>
#include <cstring>
#include <string>

static
std::string
label_string(const std::array<char,32> &arr_)
{
  const char *begin;
  const char *end;

  begin = arr_.data();
  end = static_cast<const char*>(memchr(begin,'\0',arr_.size()));
  if(end == nullptr)
    end = begin + arr_.size();

  return std::string(begin,end);
}

static
std::string
get_ext_based_on_type(const TDO::DevStream &stream_)
{
  if((stream_.device_block_size() == 2048) && (stream_.device_block_header() == 0))
    return "iso";
  if((stream_.device_block_size() == 2352) && (stream_.device_block_header() == 16))
    return "bin";
  if((stream_.device_block_size() == 4) && (stream_.device_block_header() == 0))
    return "bin";

  return "unknown";
}

static
bool
metadata_equal(const TDO::ID &a_,
               const TDO::ID &b_)
{
  return ((std::strcmp(a_.volume_id,b_.volume_id) == 0) &&
          (a_.volume_unique_id == b_.volume_unique_id) &&
          (a_.volume_block_count == b_.volume_block_count) &&
          (a_.root_unique_id == b_.root_unique_id) &&
          (a_.file_count == b_.file_count) &&
          (a_.total_data_size == b_.total_data_size));
}

static
bool
has_title(const TDO::IDVec &matches_,
          const TDO::ID   *id_)
{
  return std::any_of(matches_.begin(),matches_.end(),
                     [id_](const TDO::ID *match_)
                     {
                       return (std::strcmp(match_->name,id_->name) == 0);
                     });
}

TDO::DiscIdentifier::DiscIdentifier()
{
}

void
TDO::DiscIdentifier::identify(std::iostream &ios_)
{
  // identify() is reusable; an error must not expose a previous disc's evidence.
  disc_image_ext.clear();
  label = {};
  fsstats = TDO::FilesystemStats();
  romtag_md5 = {};
  normalized_data_size.reset();
  content_md5.reset();
  reference_metadata_match = false;
  verified_matches.clear();
  full_matches.clear();
  partial_matches.clear();

  TDO::DevStream stream(ios_);
  stream.setup();
  stream.data_byte_seek(0);
  stream.read(label);
  fsstats.collect(stream);
  romtag_md5 = TDO::disc_romtag_digest(stream.romtags());
  disc_image_ext = ::get_ext_based_on_type(stream);

  const auto volume_id = ::label_string(label.volume_identifier);
  const TDO::ID id = {
    nullptr,volume_id.c_str(),label.volume_unique_identifier,
    label.volume_block_count,label.root_unique_identifier,
    fsstats.file_count,fsstats.total_data_size
  };
  TDO::disc_ids_find_full_matches(id,full_matches);
  TDO::disc_ids_find_partial_matches(id,full_matches,partial_matches);

  const auto *reference_end = TDO::disc_references + TDO::disc_references_count;
  const bool has_reference = std::any_of(TDO::disc_references,reference_end,
                                        [&id](const TDO::DiscReference &reference_)
                                        {
                                          return ::metadata_equal(id,reference_.id);
                                        });
  if(!has_reference)
    return;

  normalized_data_size = TDO::disc_normalized_size(stream);
  if(!normalized_data_size)
    return;

  reference_metadata_match = true;
  // A qualified metadata tuple cannot retain legacy certainty when stronger
  // evidence disagrees (including a different tag digest or physical size).
  for(const auto *match : full_matches)
    if(!::has_title(partial_matches,match))
      partial_matches.push_back(match);
  full_matches.clear();

  const auto fingerprint_parameters_match =
    [this,&id](const TDO::DiscReference &reference_)
    {
      return (::metadata_equal(id,reference_.id) &&
              (reference_.data_size == *normalized_data_size) &&
              (reference_.romtag_md5 == romtag_md5));
    };
  if(!std::any_of(TDO::disc_references,reference_end,fingerprint_parameters_match))
    return;

  content_md5 = TDO::disc_content_digest(stream,*normalized_data_size);
  for(const auto *reference = TDO::disc_references; reference != reference_end; reference++)
    if(fingerprint_parameters_match(*reference) &&
       (reference->data_md5 == *content_md5) &&
       !::has_title(verified_matches,&reference->id))
      verified_matches.push_back(&reference->id);
  partial_matches.erase(std::remove_if(partial_matches.begin(),partial_matches.end(),
                                       [this](const TDO::ID *match_)
                                       {
                                         return ::has_title(verified_matches,match_);
                                       }),
                        partial_matches.end());
}
