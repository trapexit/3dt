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

#include "log.hpp"
#include "fmt.hpp"
#include "json.hpp"
#include "options.hpp"
#include "subcmd.hpp"
#include "temp_path.hpp"
#include "tdo_directory_record.hpp"
#include "tdo_disc_format.hpp"
#include "tdo_disc_label.hpp"
#include "tdo_disc_packer.hpp"
#include "tdo_disc_signer.hpp"
#include "tdo_file_stream.hpp"
#include "tdo_fs_walker.hpp"
#include "tdo_rsa.hpp"
#include "tdo_safe_narrow.hpp"
#include "crc32b_file.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <initializer_list>
#include <limits>
#include <optional>
#include <random>
#include <stdexcept>
#include <unordered_map>
#include <vector>

namespace fs = std::filesystem;

namespace
{
  using json = nlohmann::json;
  using Entry = TDO::DiscManifestEntry;
  using EntryKind = TDO::DiscManifestEntryKind;

  static constexpr u32 FIRST_FILE_BLOCK = 2;
  // Retail discs reserve fixed slots for DIPIR's payloads: boot_code in
  // blocks 2-5, os_code in blocks 6-69, misc_code from block 70. The XPort
  // ODE replaces boot_code and os_code with its own patched copies, served
  // from each ROMTag's start block until fully read. Its os_code replacement
  // fills the 64-block retail slot, so anything DIPIR reads before os_code
  // (misc_code) must start past that slot.
  static constexpr u32 RETAIL_OS_CODE_BLOCK = 6;
  static constexpr u32 RETAIL_MISC_CODE_BLOCK = 70;
  static constexpr const char *DEFAULT_LAYOUT_FILENAME = "layout.json";

  struct LayoutRecord
  {
    std::string path;
    std::string name;
    u32         flags;
    u32         unique_identifier;
    u32         type;
    u32         block_size;
    u32         byte_count;
    u32         block_count;
    u32         burst;
    u32         gap;
    u32         start_block;
    u32         record_file_offset;
    u32         record_size;
    std::vector<u32> avatar_list;
    u32         order;
  };

  struct AllocatedRange
  {
    u64         start_block;
    u64         end_block;
    std::string label;
    std::string special_key;
    bool        implicit;
  };

  typedef std::unordered_map<std::string,LayoutRecord> LayoutMap;

  static
  std::string
  lowercase(const std::string &str_)
  {
    std::string rv;

    for(unsigned char c : str_)
      {
        if((c >= 'A') && (c <= 'Z'))
          c += 'a' - 'A';
        rv.push_back(static_cast<char>(c));
      }

    return rv;
  }

  static
  std::string
  path_key(const fs::path &path_)
  {
    return lowercase(path_.lexically_normal().generic_string());
  }

  static
  std::string
  display_path(const fs::path &path_)
  {
    std::string path;

    path = path_.generic_string();
    return path.empty() ? std::string("/") : path;
  }
  static
  std::string
  display_path(const TDO::OperaPath &path_)
  {
    const std::string path = path_.display();

    return path.empty() ? std::string("/") : path;
  }


  // Identify the synthetic entries by kind, never by host path. Layout replay
  // restores raw OperaFS names, and a payload whose components normalize to
  // "disc label" or "rom_tags" must not inherit the synthetic entry's
  // fixed-block placement rules.
  static
  std::string
  special_key(const Entry &entry_)
  {
    if(entry_.kind == EntryKind::DiscLabel)
      return "disc label";
    if(entry_.kind == EntryKind::ROMTags)
      return "rom_tags";

    return {};
  }

  static
  bool
  is_unpacked_metadata_file(const fs::path &path_)
  {
    const std::string key = lowercase(path_.filename().string());

    return ((key == DEFAULT_LAYOUT_FILENAME) ||
            (key == "disc label") ||
            (key == "rom_tags") ||
            (key == "signatures"));
  }

  static
  std::string
  range_string(const AllocatedRange &range_)
  {
    if(range_.end_block == (range_.start_block + 1))
      return std::to_string(range_.start_block);

    return (std::to_string(range_.start_block) + "-" +
            std::to_string(range_.end_block - 1));
  }

  static
  bool
  same_name(const Entry      &entry_,
            const char *const name_)
  {
    return (lowercase(entry_.name) == name_);
  }
  static
  bool
  ascii_case_equal(const std::string &lhs_,
                   const char        *rhs_)
  {
    const std::size_t rhs_size = std::strlen(rhs_);

    if(lhs_.size() != rhs_size)
      return false;
    for(std::size_t i = 0; i < rhs_size; i++)
      {
        unsigned char lhs = static_cast<unsigned char>(lhs_[i]);
        unsigned char rhs = static_cast<unsigned char>(rhs_[i]);

        if((lhs >= 'A') && (lhs <= 'Z'))
          lhs += 'a' - 'A';
        if((rhs >= 'A') && (rhs <= 'Z'))
          rhs += 'a' - 'A';
        if(lhs != rhs)
          return false;
      }
    return true;
  }

  static
  bool
  opera_path_is(const TDO::OperaPath             &path_,
                std::initializer_list<const char*> components_)
  {
    if(path_.components.size() != components_.size())
      return false;

    auto component = path_.components.begin();
    for(const char *expected : components_)
      {
        if(!ascii_case_equal(*component,expected))
          return false;
        ++component;
      }
    return true;
  }


  static
  u32
  random_unique_identifier()
  {
    std::random_device random_device;
    std::uniform_int_distribution<u32> distribution(1,std::numeric_limits<u32>::max());

    return distribution(random_device);
  }

  static void reject_symlink(const fs::directory_entry &);

  fs::path
  _find_lowercase(const fs::path    &basepath_,
                  const std::string &filename_)
  {
    std::string filename;

    filename = lowercase(filename_);

    for(const auto &dirent : fs::directory_iterator(basepath_))
      {
        reject_symlink(dirent);
        if(!dirent.is_regular_file())
          continue;
        if(lowercase(dirent.path().filename().string()) != filename)
          continue;

        return dirent.path();
      }

    throw std::runtime_error(filename + " not found");

    return {};
  }

  fs::path
  _find_launchme(const fs::path &basepath_)
  {
    return _find_lowercase(basepath_,"launchme");
  }

  static
  std::optional<fs::path>
  _try_find_bannerscreen(const fs::path &basepath_)
  {
    for(const auto &dirent : fs::directory_iterator(basepath_))
      {
        reject_symlink(dirent);
        if(!dirent.is_regular_file())
          continue;
        if(lowercase(dirent.path().filename().string()) != "bannerscreen")
          continue;

        return dirent.path();
      }

    return std::nullopt;
  }

  static
  void
  apply_pack_unique_identifiers(const Options::Pack &options_,
                                TDO::DiscManifest   &manifest_,
                                const bool           preserve_unspecified_ = false)
  {
    if(!preserve_unspecified_ || options_.volume_unique_identifier_set)
      {
        if(options_.volume_unique_identifier_set)
          {
            manifest_.disc_label.volume_unique_identifier =
              (options_.volume_unique_identifier != 0 ?
               options_.volume_unique_identifier :
               random_unique_identifier());
          }
        else
          {
            const auto bannerscreen = _try_find_bannerscreen(options_.input);
            manifest_.disc_label.volume_unique_identifier =
              (bannerscreen ? crc32b_file(*bannerscreen) : random_unique_identifier());
          }
      }
    if(!preserve_unspecified_ || options_.root_unique_identifier_set)
      manifest_.disc_label.root_unique_identifier =
        (options_.root_unique_identifier_set ?
         (options_.root_unique_identifier != 0 ?
          options_.root_unique_identifier :
          random_unique_identifier()) :
         crc32b_file(_find_launchme(options_.input)));
    manifest_.root.unique_identifier = manifest_.disc_label.root_unique_identifier;
  }

  static
  u32
  block_count_for_size(u64 size_,
                       u32 block_size_ = TDO::BLOCK_SIZE)
  {
    if(size_ == 0)
      return 0;
    if(block_size_ == 0)
      throw Error("block size must be non-zero");

    return TDO::checked_narrow_u64_to_u32(((size_ + block_size_ - 1) / block_size_),
                                          "block count");
  }

  static
  u32
  physical_block_count(const Entry &entry_)
  {
    u64 bytes;

    if(entry_.block_count == 0)
      return 0;
    if(entry_.block_size == 0)
      throw Error("block size must be non-zero");

    bytes = static_cast<u64>(entry_.block_count) * entry_.block_size;

    return TDO::checked_narrow_u64_to_u32(((bytes + TDO::BLOCK_SIZE - 1) / TDO::BLOCK_SIZE),
                                          "physical block count");
  }

  static
  u32
  type_from_string(const std::string &str_)
  {
    u32 type;
    std::string padded;

    type = 0;
    padded = str_;
    padded.resize(4,' ');
    for(char c : padded)
      type = ((type << 8) | static_cast<u8>(c));

    return type;
  }

  static
  u32
  file_type(const fs::path &path_)
  {
    std::string ext;

    ext = path_.extension().string();
    if(ext.empty())
      return 0;
    if(ext[0] == '.')
      ext.erase(ext.begin());
    if(ext.empty())
      return 0;
    if(ext.size() > 4)
      ext.resize(4);

    return type_from_string(ext);
  }

  static
  bool
  is_supported_source(const fs::directory_entry &entry_)
  {
    return (entry_.is_directory() || entry_.is_regular_file());
  }

  static
  void
  reject_symlink(const fs::directory_entry &entry_)
  {
    std::error_code ec;
    const bool is_link = fs::is_symlink(entry_.path(),ec);
    // Match reject_symlink_path: fs::is_symlink(path, ec) returns false
    // in both the "not a symlink" and "status query failed" cases.
    // Treat any error as fail-closed to avoid silently passing a real
    // symlink whose stat() failed for a permission/race reason. The
    // throwing directory_entry::is_symlink() overload would surface a
    // generic filesystem_error for the same condition.
    if(ec)
      throw Error("failed to determine symlink status of pack source: " +
                  entry_.path().string() + ": " + ec.message());
    if(is_link)
      throw Error("symlinks are not supported as pack sources: " +
                  entry_.path().string());
  }

  static
  void
  reject_symlink_path(const fs::path &path_)
  {
    std::error_code ec;
    const bool is_link = fs::is_symlink(path_,ec);
    // fs::is_symlink(path, ec) returns false in both the "not a
    // symlink" and "status query failed" cases. Treat any error as
    // fail-closed to avoid silently passing a real symlink whose
    // stat() failed for a permission/race reason.
    if(ec)
      throw Error("failed to determine symlink status of pack source: " +
                  path_.string() + ": " + ec.message());
    if(is_link)
      throw Error("symlinks are not supported as pack sources: " +
                  path_.string());
  }

  static
  std::string
  printable_filename(const std::string &name_)
  {
    std::string out;
    out.reserve(name_.size());
    for(char c : name_)
      {
        const unsigned char uc = static_cast<unsigned char>(c);
        if(uc < 0x20 || uc == 0x7f)
          {
            char buf[5];
            std::snprintf(buf,sizeof(buf),"\\x%02x",uc);
            out.append(buf);
          }
        else
          {
            out.push_back(c);
          }
      }
    return out;
  }

  static
  void
  validate_filename(const std::string &name_)
  {
    if(name_.empty())
      throw Error("empty filename is not supported");
    if(name_.size() >= FILESYSTEM_MAX_NAME_LEN)
      throw Error("filename is too long for OperaFS: " + printable_filename(name_));
    if((name_ == ".") || (name_ == ".."))
      throw Error("reserved filename is not supported: " + name_);
    for(char c : name_)
      {
        if(c == '/' || c == '\\')
          throw Error("filename contains path separator: " + printable_filename(name_));
      }
  }

  static
  std::unique_ptr<Entry>
  make_entry(const fs::directory_entry &dirent_)
  {
    auto entry = std::make_unique<Entry>();

    entry->src_path           = dirent_.path();
    entry->name               = dirent_.path().filename().string();
    entry->kind               = EntryKind::Normal;
    entry->directory          = dirent_.is_directory();
    entry->unique_identifier  = 0;
    entry->type               = (entry->directory ? DR_TYPE_DIRECTORY : file_type(dirent_.path()));
    entry->flags              = DR_FLAG_IS_READONLY;
    entry->block_size         = TDO::BLOCK_SIZE;
    entry->byte_count         = 0;
    entry->data_byte_count    = 0;
    entry->block_count        = 0;
    entry->burst              = 0;
    entry->gap                = 0;
    entry->start_block        = 0;
    entry->record_file_offset = 0;
    entry->record_size        = 0;

    validate_filename(entry->name);

    if(entry->directory)
      {
        entry->flags |= (DR_FLAG_IS_DIRECTORY | DR_FLAG_IS_FOR_FILESYSTEM);
      }
    else
      {
        u64 size;
        std::error_code ec;

        size = fs::file_size(dirent_.path(),ec);
        if(ec)
          throw Error("failed to stat input file: " +
                      dirent_.path().string() + ": " + ec.message());
        entry->byte_count      = TDO::checked_narrow_u64_to_u32(size,"file size");
        entry->data_byte_count = entry->byte_count;
        entry->block_count     = block_count_for_size(size);
      }

    return entry;
  }

  static
  void
  read_directory(const fs::path &path_,
                 Entry         &parent_,
                 bool           root_ = true)
  {
    std::vector<fs::directory_entry> dirents;

    for(const auto &dirent : fs::directory_iterator(path_))
      {
        reject_symlink(dirent);
        // Files emitted by unpack describe the source image and may be
        // consumed above for layout replay, but they are never OperaFS
        // payload.  In particular, root layout.json must not reappear in an
        // unpack -> pack result.
        if(root_ && dirent.is_regular_file() && is_unpacked_metadata_file(dirent.path()))
          continue;
        if(!is_supported_source(dirent))
          throw Error("unsupported filesystem entry: " + dirent.path().string());
        dirents.emplace_back(dirent);
      }

    std::sort(dirents.begin(),
              dirents.end(),
              [](const fs::directory_entry &lhs_,
                 const fs::directory_entry &rhs_)
              {
                return lhs_.path().filename() < rhs_.path().filename();
              });

    for(const auto &dirent : dirents)
      {
        auto entry = make_entry(dirent);

        if(entry->directory)
          read_directory(dirent.path(),*entry,false);

        parent_.children.emplace_back(std::move(entry));
      }
  }
  static
  std::string
  opera_path_key(const TDO::OperaPath &path_)
  {
    std::string key;

    for(const auto &component : path_.components)
      {
        key += std::to_string(component.size());
        key += ":";
        key += component;
      }
    return key;
  }

  class ImageManifestCallbacks final : public TDO::FSWalker::Callbacks
  {
  public:
    ImageManifestCallbacks(const fs::path &source_,
                           Entry          &root_)
      : _source(source_)
    {
      _directories.emplace(std::string(),&root_);
    }

    Error
    raw_entry(const TDO::OperaPath      &parent_,
              const std::string          &filename_,
              const TDO::DirectoryRecord &record_,
              const uint32_t,
              TDO::DevStream&)
    {
      const std::string parent_key = opera_path_key(parent_);
      const auto parent = _directories.find(parent_key);

      if(parent == _directories.end())
        return Error("missing source image manifest parent: " + parent_.display());

      if(parent_.components.empty())
        {
          const std::string key = lowercase(filename_);

          if((key == "disc label") ||
             (key == "rom_tags") ||
             (key == "signatures"))
            return Error();
        }

      auto entry = std::make_unique<Entry>();

      entry->src_path           = _source;
      entry->source_disc_image  = !record_.is_directory();
      entry->source_avatar_list = record_.avatar_list;
      entry->name               = filename_;
      entry->kind               = EntryKind::Normal;
      entry->directory          = record_.is_directory();
      entry->unique_identifier  = record_.unique_identifier;
      entry->type               = record_.type;
      entry->flags              = (record_.flags & ~DR_FLAG_LAST_IN_MASK);
      entry->block_size         = TDO::BLOCK_SIZE;
      entry->byte_count         = record_.byte_count;
      entry->data_byte_count    = record_.byte_count;
      entry->block_count        = (entry->directory ?
                                   0 :
                                   block_count_for_size(record_.byte_count));
      entry->burst              = 0;
      entry->gap                = 0;
      entry->start_block        = 0;
      entry->record_file_offset = 0;
      entry->record_size        = 0;

      Entry *const child = entry.get();
      parent->second->children.emplace_back(std::move(entry));

      if(child->directory)
        _directories.emplace(opera_path_key(parent_.child(filename_)),child);

      return Error();
    }

    Error
    invalid_filename(const std::filesystem::path &parent_,
                     const std::string           &filename_,
                     const TDO::DirectoryRecord  &record_,
                     const uint32_t,
                     const Error                 &err_,
                     TDO::DevStream&)
    {
      // The record cannot be represented in the rebuilt image, so it is
      // dropped. Warn like the pre-alias unpack path did: this is silent
      // data loss otherwise.
      fmt::print(stderr,"3dt: warning: {} - {}\n",
                 err_.str,
                 TDO::display_path(parent_,filename_));
      if(record_.is_directory())
        fmt::print(stderr,"3dt: warning: dropping directory {} and its contents\n",
                   TDO::display_path(parent_,filename_));

      return Error();
    }

  private:
    fs::path                               _source;
    std::unordered_map<std::string,Entry*> _directories;
  };

  static
  void
  read_image(const fs::path &path_,
             Entry          &root_)
  {
    TDO::FileStream stream;

    stream.open(path_);
    ImageManifestCallbacks callbacks(path_,root_);
    TDO::FSWalker walker(stream,callbacks);
    walker.walk();
  }


  static
  void
  validate_operafs_namespace(const Entry    &entry_,
                             const fs::path &path_)
  {
    std::unordered_map<std::string,const Entry*> names;

    for(const auto &child : entry_.children)
      {
        const std::string key = lowercase(child->name);
        const auto result = names.emplace(key,child.get());

        if(!result.second)
          {
            throw Error(fmt::format(
              "OperaFS filename collision in {}: \"{}\" and \"{}\" "
              "compare equal under ASCII case-insensitive lookup",
              display_path(path_),
              printable_filename(result.first->second->name),
              printable_filename(child->name)));
          }

        if(child->directory)
          validate_operafs_namespace(*child,path_ / child->name);
      }
  }

  static
  Entry*
  find_root_child(Entry       &root_,
                  const char  *name_)
  {
    for(auto &entry : root_.children)
      {
        if(same_name(*entry,name_))
          return entry.get();
      }

    return nullptr;
  }

  static
  Entry&
  add_root_child(Entry       &root_,
                 const char  *name_)
  {
    auto entry = std::make_unique<Entry>();

    entry->name               = name_;
    entry->kind               = EntryKind::Normal;
    entry->directory          = false;
    entry->unique_identifier  = 0;
    entry->type               = 0;
    entry->flags              = DR_FLAG_IS_READONLY;
    entry->block_size         = TDO::BLOCK_SIZE;
    entry->byte_count         = 0;
    entry->data_byte_count    = 0;
    entry->block_count        = 0;
    entry->burst              = 0;
    entry->gap                = 0;
    entry->start_block        = 0;
    entry->record_file_offset = 0;
    entry->record_size        = 0;

    root_.children.emplace_back(std::move(entry));

    return *root_.children.back();
  }

  static
  Entry&
  get_or_add_synthetic_entry(Entry       &root_,
                             const char  *lookup_name_,
                             const char  *entry_name_)
  {
    Entry *entry = find_root_child(root_,lookup_name_);

    if(entry == nullptr)
      return add_root_child(root_,entry_name_);
    if(entry->directory)
      {
        throw Error(fmt::format(
          "reserved OperaFS file \"{}\" cannot be a directory",
          printable_filename(entry->name)));
      }

    return *entry;
  }

  static
  void
  setup_disc_label_entry(Entry &entry_)
  {
    entry_.name            = "Disc label";
    entry_.kind            = EntryKind::DiscLabel;
    entry_.directory       = false;
    entry_.type            = DR_TYPE_LABEL;
    entry_.flags           = (DR_FLAG_IS_READONLY | DR_FLAG_IS_FOR_FILESYSTEM);
    entry_.block_size      = TDO::BLOCK_SIZE;
    entry_.byte_count      = sizeof(TDO::DiscLabel);
    entry_.data_byte_count = 0;
    entry_.block_count     = 1;
    entry_.burst           = 0;
    entry_.gap             = 0;
    entry_.start_block     = 0;
    entry_.avatar_list     = {0};
    entry_.children.clear();
  }

  static
  void
  setup_romtags_entry(Entry &entry_)
  {
    entry_.name            = "rom_tags";
    entry_.kind            = EntryKind::ROMTags;
    entry_.directory       = false;
    entry_.type            = 0;
    entry_.flags           = DR_FLAG_IS_READONLY;
    entry_.block_size      = TDO::BLOCK_SIZE;
    entry_.byte_count      = 0;
    entry_.data_byte_count = 0;
    entry_.block_count     = 1;
    entry_.burst           = 0;
    entry_.gap             = 0;
    entry_.start_block     = 1;
    entry_.avatar_list     = {1};
    entry_.children.clear();
  }

  static
  void
  setup_signatures_entry(Entry &entry_)
  {
    entry_.name            = "signatures";
    entry_.kind            = EntryKind::Signatures;
    entry_.directory       = false;
    entry_.type            = 0;
    entry_.flags           = DR_FLAG_IS_READONLY;
    entry_.block_size      = TDO::BLOCK_SIZE;
    // Portfolio's count-zero app-digest path requires the ROMTag and file
    // entry to exist, but returns before reading the payload. Keep one block
    // allocated so the ROMTag has a real avatar while advertising no data.
    entry_.byte_count      = 0;
    entry_.data_byte_count = 0;
    entry_.block_count     = 1;
    entry_.burst           = 0;
    entry_.gap             = 0;
    entry_.children.clear();
  }

  static
  void
  sort_root_entries(Entry &root_)
  {
    std::sort(root_.children.begin(),
              root_.children.end(),
              [](const std::unique_ptr<Entry> &lhs_,
                 const std::unique_ptr<Entry> &rhs_)
              {
                if(lhs_->kind == EntryKind::DiscLabel)
                  return true;
                if(rhs_->kind == EntryKind::DiscLabel)
                  return false;
                return (lhs_->name < rhs_->name);
              });
  }

  static
  void
  add_or_replace_synthetic_entries(Entry &root_,
                                   bool   reserve_signing_space_)
  {
    Entry *entry;

    entry = &get_or_add_synthetic_entry(root_,"disc label","Disc label");
    setup_disc_label_entry(*entry);

    entry = &get_or_add_synthetic_entry(root_,"rom_tags","rom_tags");
    setup_romtags_entry(*entry);

    if(reserve_signing_space_)
      {
        entry = &get_or_add_synthetic_entry(root_,"signatures","signatures");
        setup_signatures_entry(*entry);
      }

    sort_root_entries(root_);
  }

  static
  void
  assign_unique_identifiers(Entry &entry_,
                            u32   &next_id_)
  {
    for(auto &child : entry_.children)
      {
        child->unique_identifier = next_id_++;
        if(child->directory)
          assign_unique_identifiers(*child,next_id_);
      }
  }

  static
  u32
  parse_u32(const std::string &str_,
            const char        *label_)
  {
    char *end;
    unsigned long value;

    end = nullptr;
    value = std::strtoul(str_.c_str(),&end,0);
    if((end == str_.c_str()) || (*end != '\0'))
      throw Error(std::string("invalid layout ") + label_ + ": " + str_);
    if(value > std::numeric_limits<u32>::max())
      throw Error(std::string("layout ") + label_ + " is too large");

    return static_cast<u32>(value);
  }

  static
  u32
  json_u32(const json &json_,
           const char *label_)
  {
    if(json_.is_string())
      return parse_u32(json_.get<std::string>(),label_);
    // nlohmann/json's get<u32> truncates silently when the JSON value
    // exceeds UINT32_MAX. Route both signed and unsigned integer
    // representations through the canonical checked-narrow helpers so
    // overflow throws with the offending value in the message, matching
    // the string path's parse_u32 behavior. Reject non-integer types
    // explicitly so floats / nulls / objects don't slip through as 0.
    if(json_.is_number_unsigned())
      return TDO::checked_narrow_u64_to_u32(json_.get<u64>(),
                                            std::string("layout ") + label_);
    if(json_.is_number_integer())
      return TDO::checked_narrow_s64_to_u32(json_.get<s64>(),
                                            std::string("layout ") + label_);
    throw Error(std::string("layout ") + label_ + " is not an integer");
  }

  static
  u32
  json_u32_value(const json &json_,
                 const char *key_,
                 u32         default_)
  {
    if(!json_.contains(key_))
      return default_;
    return json_u32(json_.at(key_),key_);
  }

  static
  std::vector<u32>
  json_u32_vec(const json &json_)
  {
    std::vector<u32> rv;

    for(const auto &value : json_)
      rv.emplace_back(json_u32(value,"avatar_list"));

    return rv;
  }

  static
  void
  read_fixed_string(const json        &json_,
                    const char        *key_,
                    std::array<char,32> &dst_)
  {
    std::string value;

    dst_.fill(0);
    value = json_.value(key_,std::string());
    memcpy(&dst_[0],value.data(),std::min<std::size_t>(value.size(),dst_.size()));
  }

  static
  void
  apply_layout_disc_label(TDO::DiscManifest &manifest_,
                          const json        &layout_)
  {
    const json &label = layout_.at("disc_label");

    manifest_.disc_label.record_type =
      TDO::checked_narrow_u32_to_u8(json_u32_value(label,"record_type",RECORD_STD_VOLUME),
                                    "record_type");
    manifest_.disc_label.volume_sync_bytes.fill(VOLUME_SYNC_BYTE);
    if(label.contains("volume_sync_bytes"))
      {
        auto values = json_u32_vec(label.at("volume_sync_bytes"));
        if(values.size() > manifest_.disc_label.volume_sync_bytes.size())
          throw Error("layout volume_sync_bytes is too long");
        for(std::size_t i = 0; i < values.size(); i++)
          {
            // VSBArray slots are char (8-bit). The JSON values pass
            // through json_u32_vec, so silently truncating here would
            // mask out-of-range layout entries. Reject them instead.
            if(values[i] > std::numeric_limits<uint8_t>::max())
              throw Error("layout volume_sync_bytes value is out of range");
            manifest_.disc_label.volume_sync_bytes[i] = static_cast<char>(values[i]);
          }
      }
    manifest_.disc_label.volume_structure_version =
      TDO::checked_narrow_u32_to_u8(json_u32_value(label,"volume_structure_version",VOLUME_STRUCTURE_OPERA_READONLY),
                                    "volume_structure_version");
    manifest_.disc_label.volume_flags =
      TDO::checked_narrow_u32_to_u8(json_u32_value(label,"volume_flags",0),
                                    "volume_flags");
    read_fixed_string(label,"volume_commentary",manifest_.disc_label.volume_commentary);
    read_fixed_string(label,"volume_identifier",manifest_.disc_label.volume_identifier);
    manifest_.disc_label.volume_unique_identifier = json_u32_value(label,"volume_unique_identifier",0);
    manifest_.disc_label.volume_block_size = json_u32_value(label,"volume_block_size",TDO::BLOCK_SIZE);
    manifest_.disc_label.volume_block_count = json_u32_value(label,"volume_block_count",0);
    manifest_.disc_label.root_unique_identifier = json_u32_value(label,"root_unique_identifier",2);
    manifest_.disc_label.root_directory_block_count = json_u32_value(label,"root_directory_block_count",0);
    manifest_.disc_label.root_directory_block_size = json_u32_value(label,"root_directory_block_size",TDO::BLOCK_SIZE);
    manifest_.disc_label.root_directory_last_avatar_index = json_u32_value(label,"root_directory_last_avatar_index",0);
    if(manifest_.disc_label.root_directory_last_avatar_index >= manifest_.disc_label.root_directory_avatar_list.size())
      throw Error("layout root directory avatar list is too large");
    manifest_.disc_label.root_directory_avatar_list.fill(0);
    if(label.contains("root_directory_avatar_list"))
      {
        auto values = json_u32_vec(label.at("root_directory_avatar_list"));
        for(std::size_t i = 0; (i < values.size()) && (i < manifest_.disc_label.root_directory_avatar_list.size()); i++)
          manifest_.disc_label.root_directory_avatar_list[i] = values[i];
      }

    manifest_.root.unique_identifier = manifest_.disc_label.root_unique_identifier;
    manifest_.root.block_size = manifest_.disc_label.root_directory_block_size;
    manifest_.root.block_count = manifest_.disc_label.root_directory_block_count;
    manifest_.root.byte_count =
      TDO::checked_narrow_u64_to_u32(static_cast<u64>(manifest_.root.block_count) * manifest_.root.block_size,
                                     "root directory byte count");
    manifest_.root.avatar_list.clear();
    for(std::size_t i = 0; i <= manifest_.disc_label.root_directory_last_avatar_index; i++)
      manifest_.root.avatar_list.emplace_back(manifest_.disc_label.root_directory_avatar_list[i]);
    if(!manifest_.root.avatar_list.empty())
      manifest_.root.start_block = manifest_.root.avatar_list[0];
  }

  static
  void
  apply_layout_romtag_metadata(TDO::DiscManifest &manifest_,
                               const json        &layout_)
  {
    if(!manifest_.source_romtags.empty() || !layout_.contains("rom_tags"))
      return;

    const json &tags = layout_.at("rom_tags");
    if(!tags.is_array())
      throw Error("layout rom_tags is not an array");

    for(const auto &tag_json : tags)
      {
        TDO::ROMTag tag{};

        if(!tag_json.is_object())
          throw Error("layout rom_tags entry is not an object");
        tag.sub_systype =
          TDO::checked_narrow_u32_to_u8(json_u32(tag_json.at("sub_systype"),
                                                 "rom_tags sub_systype"),
                                        "rom_tags sub_systype");
        tag.type =
          TDO::checked_narrow_u32_to_u8(json_u32(tag_json.at("type"),
                                                 "rom_tags type"),
                                        "rom_tags type");
        tag.version =
          TDO::checked_narrow_u32_to_u8(json_u32(tag_json.at("version"),
                                                 "rom_tags version"),
                                        "rom_tags version");
        tag.revision =
          TDO::checked_narrow_u32_to_u8(json_u32(tag_json.at("revision"),
                                                 "rom_tags revision"),
                                        "rom_tags revision");
        tag.size = json_u32_value(tag_json,"size",0);
        manifest_.source_romtags.emplace_back(tag);
      }
  }

  static
  unsigned char
  hex_nibble(const char c_)
  {
    if((c_ >= '0') && (c_ <= '9'))
      return static_cast<unsigned char>(c_ - '0');
    if((c_ >= 'a') && (c_ <= 'f'))
      return static_cast<unsigned char>(10 + (c_ - 'a'));
    if((c_ >= 'A') && (c_ <= 'F'))
      return static_cast<unsigned char>(10 + (c_ - 'A'));
    throw Error("layout contains a non-hex character");
  }

  static
  std::string
  decode_hex_bytes(const std::string &hex_,
                   const char        *label_)
  {
    std::string value;

    if((hex_.size() % 2) != 0)
      throw Error(std::string("layout ") + label_ + " has an odd length");
    value.reserve(hex_.size() / 2);
    for(std::size_t i = 0; i < hex_.size(); i += 2)
      value.push_back(static_cast<char>((hex_nibble(hex_[i]) << 4) |
                                        hex_nibble(hex_[i + 1])));
    return value;
  }

  static
  std::string
  decode_path_bytes(const json &entry_json_)
  {
    if(!entry_json_.contains("path_raw_hex"))
      return entry_json_.at("path").get<std::string>();

    return decode_hex_bytes(entry_json_.at("path_raw_hex").get<std::string>(),
                            "path_raw_hex");
  }

  static
  std::string
  decode_filename_bytes(const json &entry_json_)
  {
    std::string name;

    if(entry_json_.contains("filename_raw_hex"))
      {
        name =
          decode_hex_bytes(entry_json_.at("filename_raw_hex").get<std::string>(),
                           "filename_raw_hex");
        const std::size_t terminator = name.find('\0');
        if(terminator != std::string::npos)
          name.resize(terminator);
      }
    else
      {
        name = fs::path(decode_path_bytes(entry_json_)).filename().string();
      }

    if(name.empty())
      throw Error("layout filename is empty");
    // A 32-byte name would fill dir_FileName[] end-to-end with no room for
    // the terminator. The on-disc limit is 31 bytes plus the NUL, matching the
    // host-directory check above.
    if(name.size() >= FILESYSTEM_MAX_NAME_LEN)
      throw Error("layout filename exceeds the 31-byte OperaFS limit: " +
                  printable_filename(name));

    return name;
  }

  static
  LayoutMap
  read_layout(const fs::path    &layout_,
              TDO::DiscManifest &manifest_)
  {
    LayoutMap records;
    std::ifstream is;
    u32 order;
    json layout;

    is.open(layout_);
    if(!is)
      throw Error("failed to open layout file: " + layout_.string());

    is >> layout;
    if(layout.value("format",std::string()) != "3dt-operafs-layout")
      throw Error("unsupported layout manifest format");
    if(layout.contains("image") &&
       (layout["image"].value("device_block_data_size",TDO::BLOCK_SIZE) != TDO::BLOCK_SIZE))
      throw Error("packing NVRAM or other non-2048-byte images is not supported yet");
    apply_layout_disc_label(manifest_,layout);
    // An unpack-generated layout records the source table's authoritative
    // signed extent and known-good version/revision values. Preserve those
    // during regeneration just as repack does; Orbatak's retail boot_code is
    // 0.0 in its AIF metadata and cannot otherwise be recovered from the
    // payload alone.
    apply_layout_romtag_metadata(manifest_,layout);
    manifest_.total_blocks = manifest_.disc_label.volume_block_count;
    manifest_.replay_layout = true;

    order = 0;
    for(const auto &entry_json : layout.at("entries"))
      {
        LayoutRecord record;

        if(entry_json.contains("host_path"))
          record.path = fs::path(entry_json.at("host_path").get<std::string>())
            .lexically_normal().generic_string();
        else
          record.path = fs::path(decode_path_bytes(entry_json))
            .lexically_normal().generic_string();
        record.name               = decode_filename_bytes(entry_json);
        record.flags              = json_u32(entry_json.at("flags"),"flags");
        record.unique_identifier  = json_u32(entry_json.at("unique_identifier"),"unique_identifier");
        record.type               = json_u32(entry_json.at("type"),"type");
        record.block_size         = json_u32_value(entry_json,"block_size",TDO::BLOCK_SIZE);
        record.byte_count         = json_u32_value(entry_json,"byte_count",0);
        record.block_count        = json_u32_value(entry_json,"block_count",0);
        record.burst              = json_u32_value(entry_json,"burst",0);
        record.gap                = json_u32_value(entry_json,"gap",0);
        record.start_block        = json_u32_value(entry_json,"start_block",0);
        record.record_file_offset = json_u32_value(entry_json,"record_file_offset",0);
        record.record_size        = json_u32_value(entry_json,"record_size",0);
        if(entry_json.contains("avatar_list"))
          record.avatar_list = json_u32_vec(entry_json.at("avatar_list"));
        if(record.avatar_list.empty())
          record.avatar_list = {record.start_block};
        record.start_block = record.avatar_list[0];
        record.order = order++;

        if(!records.emplace(path_key(record.path),record).second)
          throw Error("duplicate layout host path: " + record.path);
      }

    return records;
  }

  static
  void
  apply_layout_record(Entry              &entry_,
                      const LayoutRecord &record_)
  {
    entry_.unique_identifier  = record_.unique_identifier;
    entry_.type               = record_.type;
    entry_.flags              = (record_.flags & ~DR_FLAG_LAST_IN_MASK);
    entry_.block_size         = record_.block_size;
    entry_.byte_count         = record_.byte_count;
    entry_.data_byte_count    = record_.byte_count;
    entry_.block_count        = record_.block_count;
    entry_.burst              = record_.burst;
    entry_.gap                = record_.gap;
    entry_.start_block        = record_.start_block;
    entry_.record_file_offset = record_.record_file_offset;
    entry_.record_size        = record_.record_size;
    entry_.avatar_list        = record_.avatar_list;
    entry_.name               = record_.name;
    entry_.layout_order       = record_.order;
    if(entry_.directory)
      entry_.flags |= DR_FLAG_IS_DIRECTORY;
    else
      entry_.flags &= ~DR_FLAG_IS_DIRECTORY;
  }

  static
  u32
  layout_order(const Entry &entry_)
  {
    u32 order = entry_.layout_order;

    for(const auto &child : entry_.children)
      order = std::min(order,layout_order(*child));

    return order;
  }

  static
  bool
  apply_layout(Entry           &entry_,
               const fs::path  &entry_path_,
               const LayoutMap &layout_)
  {
    std::vector<Entry::Ptr> children;

    for(auto &child : entry_.children)
      {
        fs::path child_path;
        bool keep;

        child_path = entry_path_ / child->name;

        auto it = layout_.find(path_key(child_path));
        keep = (it != layout_.end());

        if(child->directory)
          keep = (apply_layout(*child,child_path,layout_) || keep);

        if(it != layout_.end())
          apply_layout_record(*child,it->second);

        if(keep)
          children.emplace_back(std::move(child));
      }

    std::vector<std::pair<u32,Entry::Ptr>> ordered;
    ordered.reserve(children.size());
    for(auto &child : children)
      ordered.emplace_back(layout_order(*child),std::move(child));

    std::sort(ordered.begin(),
              ordered.end(),
              [](const auto &lhs_,
                 const auto &rhs_)
              {
                if(lhs_.first != rhs_.first)
                  return (lhs_.first < rhs_.first);
                return (lhs_.second->name < rhs_.second->name);
              });

    children.clear();
    for(auto &p : ordered)
      children.emplace_back(std::move(p.second));

    entry_.children = std::move(children);

    return !entry_.children.empty();
  }

  static
  void
  refresh_replay_file_sizes(Entry          &entry_,
                            const fs::path &entry_path_)
  {
    if((entry_.block_count > 0) && (entry_.block_size == 0))
      throw Error("layout entry has zero block size: " +
                  display_path(entry_path_));

    if(entry_.directory)
      {
        u32 required_blocks;

        required_blocks = TDO::directory_block_count(entry_);
        if(entry_.block_count < required_blocks)
          throw Error("layout directory allocation too small: " +
                      display_path(entry_path_) + " needs " +
                      std::to_string(required_blocks) +
                      " blocks but has " +
                      std::to_string(entry_.block_count));
        entry_.byte_count = TDO::checked_narrow_u64_to_u32(static_cast<u64>(entry_.block_count) * entry_.block_size,
                                                           "directory byte count");
      }
    else if(entry_.kind == EntryKind::Normal)
      {
        u64 source_size;
        std::error_code ec;

        if(entry_.src_path.empty())
          throw Error("layout entry has no source file: " + entry_path_.generic_string());

        source_size = fs::file_size(entry_.src_path,ec);
        if(ec)
          throw Error("failed to stat layout source file: " +
                      entry_.src_path.string() + " (" +
                      display_path(entry_path_) + "): " + ec.message());

        entry_.byte_count = TDO::checked_narrow_u64_to_u32(source_size,"file byte count");
        entry_.data_byte_count = entry_.byte_count;
      }

    for(auto &child : entry_.children)
      refresh_replay_file_sizes(*child,entry_path_ / child->name);
  }

  static
  void
  validate_replay_file_capacities(const Entry    &entry_,
                                  const fs::path &entry_path_)
  {
    if(!entry_.directory && (entry_.kind == EntryKind::Normal))
      {
        const u64 capacity = static_cast<u64>(entry_.block_count) * entry_.block_size;
        const u64 required_size = std::max<u64>(entry_.byte_count,
                                                entry_.data_byte_count);
        if(required_size > capacity)
          throw Error("layout byte count exceeds allocation: " +
                      display_path(entry_path_));

        const u32 required_blocks = block_count_for_size(required_size,
                                                         entry_.block_size);
        if(entry_.block_count < required_blocks)
          throw Error("layout file allocation too small: " +
                      display_path(entry_path_) + " needs " +
                      std::to_string(required_blocks) +
                      " blocks but has " +
                      std::to_string(entry_.block_count));
      }

    for(const auto &child : entry_.children)
      validate_replay_file_capacities(*child,entry_path_ / child->name);
  }

  static
  u32
  signed_romtag_type_for_path(const TDO::OperaPath &path_,
                              const bool             include_banner_)
  {
    if(opera_path_is(path_,{"system","kernel","boot_code"}))
      return RSA_NEWKNEWNEWGNUBOOT;
    if(opera_path_is(path_,{"system","kernel","os_code"}))
      return RSA_OS;
    if(opera_path_is(path_,{"system","kernel","misc_code"}))
      return RSA_MISCCODE;
    if(include_banner_ && opera_path_is(path_,{"bannerscreen"}))
      return RSA_APPSPLASH;

    return 0;
  }

  static
  u32
  source_romtag_size(const TDO::ROMTagVec &romtags_,
                     const u32             type_)
  {
    for(const auto &romtag : romtags_)
      {
        if(romtag.type == type_)
          return romtag.size;
        if((type_ == RSA_MISCCODE) && (romtag.type == RSA_OLD_MISCCODE))
          return romtag.size;
      }

    return 0;
  }

  static
  std::vector<char>
  read_manifest_file(const Entry          &entry_,
                     const TDO::OperaPath &entry_path_,
                     const u32             byte_count_)
  {
    std::ifstream is;
    std::vector<char> data(byte_count_);

    if(data.empty())
      throw Error("signed payload is empty: " + display_path(entry_path_));

    if(entry_.source_disc_image)
      {
        if(entry_.source_avatar_list.empty())
          throw Error("signed payload has no source avatar: " +
                      display_path(entry_path_));

        TDO::FileStream stream;
        stream.open(entry_.src_path);
        stream.setup();
        stream.read_data_bytes(data.data(),
                               static_cast<s64>(
                                 static_cast<u64>(entry_.source_avatar_list[0]) *
                                 stream.device_block_data_size()),
                               static_cast<s64>(data.size()));
        return data;
      }
    is.open(entry_.src_path,std::ios::binary);
    if(!is)
      throw Error("failed to open signed payload: " + entry_.src_path.string());
    is.read(data.data(),static_cast<std::streamsize>(data.size()));
    if((is.gcount() != static_cast<std::streamsize>(data.size())) || is.bad())
      throw Error("failed to read signed payload: " + entry_.src_path.string());

    return data;
  }

  static
  void
  reserve_signed_payload_storage(Entry                 &entry_,
                                 const TDO::OperaPath  &entry_path_,
                                 const bool             replay_layout_,
                                 const bool             include_banner_,
                                 const TDO::ROMTagVec  &source_romtags_)
  {
    if(!entry_.directory && (entry_.kind == EntryKind::Normal))
      {
        const u32 type = signed_romtag_type_for_path(entry_path_,include_banner_);

        if(type != 0)
          {
            const u32 source_size = entry_.data_byte_count;
            const u64 capacity = static_cast<u64>(entry_.block_count) * entry_.block_size;

            // Only BannerScreen has a standard-extent truncation policy.
            // Preserve replay layout's original capacity check for every
            // other signed component before its structural extent is
            // normalized below.
            if(replay_layout_ &&
               (type != RSA_APPSPLASH) &&
               (source_size > capacity))
              throw Error("layout byte count exceeds allocation: " +
                          display_path(entry_path_));

            const u32 inspection_size =
              ((type == RSA_APPSPLASH) ?
               std::min(source_size,TDO::APP_SPLASH_PAL_PAYLOAD_SIZE) :
               source_size);
            const std::vector<char> data = read_manifest_file(entry_,
                                                              entry_path_,
                                                              inspection_size);
            const TDO::SignedROMTagPayloadLayout layout =
              TDO::inspect_signed_romtag_payload(type,
                                                 data,
                                                 source_size,
                                                 source_romtag_size(source_romtags_,type));

            if((type != RSA_APPSPLASH) &&
               (entry_.data_byte_count > layout.payload_size) &&
               (entry_.data_byte_count < layout.signed_size))
              throw Error("signed payload has a partial signature trailer: " +
                          display_path(entry_path_));

            // A complete existing trailer may be copied into the temporary
            // image so the known-payload metadata oracle can still recognize
            // legacy boot_code; signing replaces every trailer before output.
            // An unsigned source copies only its structural payload. The
            // filesystem-visible size includes the newly reserved trailer,
            // matching the normal retail component convention.
            entry_.data_byte_count =
              ((type == RSA_APPSPLASH) ?
               layout.payload_size :
               ((source_size >= layout.signed_size) ?
                layout.signed_size :
                layout.payload_size));
            entry_.byte_count = layout.signed_size;

            const u64 required_size = std::max<u64>(entry_.byte_count,
                                                    layout.signed_size);
            if(replay_layout_)
              {
                if(required_size > capacity)
                  throw Error("layout allocation has no room for signature storage: " +
                              display_path(entry_path_));
              }
            else
              {
                entry_.block_count = block_count_for_size(required_size,
                                                          entry_.block_size);
              }
          }
      }

    for(auto &child : entry_.children)
      reserve_signed_payload_storage(*child,
                                     entry_path_.child(child->name),
                                     replay_layout_,
                                     include_banner_,
                                     source_romtags_);
  }

  static
  void
  compute_directory_sizes(Entry &entry_)
  {
    if(!entry_.directory)
      return;

    entry_.block_count = TDO::directory_block_count(entry_);
    entry_.byte_count  = TDO::checked_narrow_u64_to_u32(static_cast<u64>(entry_.block_count) * TDO::BLOCK_SIZE,
                                                        "directory byte count");

    for(auto &child : entry_.children)
      compute_directory_sizes(*child);
  }

  static
  Entry*
  find_signatures_entry(Entry &entry_)
  {
    if(entry_.kind == EntryKind::Signatures)
      return &entry_;

    for(auto &child : entry_.children)
      {
        Entry *rv;

        rv = find_signatures_entry(*child);
        if(rv != nullptr)
          return rv;
      }

    return nullptr;
  }

  static
  void
  reserve_signatures_placeholder(Entry &root_)
  {
    Entry *entry;

    entry = find_signatures_entry(root_);
    if(entry == nullptr)
      throw Error("layout removed required signatures file");

    entry->byte_count = 0;
    entry->data_byte_count = 0;
    entry->block_count = std::max<u32>(entry->block_count,1);
  }

  static
  u32
  max_allocated_block(const Entry &entry_)
  {
    u32 max_block;
    u32 physical_blocks;

    max_block = 0;
    physical_blocks = physical_block_count(entry_);
    for(auto avatar : entry_.avatar_list)
      max_block = std::max(max_block,
                           TDO::checked_narrow_u64_to_u32(static_cast<u64>(avatar) + physical_blocks,
                                                          "allocated block"));
    if(entry_.avatar_list.empty() && (entry_.block_count > 0))
      max_block = std::max(max_block,
                           TDO::checked_narrow_u64_to_u32(static_cast<u64>(entry_.start_block) + physical_blocks,
                                                          "allocated block"));
    for(const auto &child : entry_.children)
      max_block = std::max(max_block,max_allocated_block(*child));

    return max_block;
  }

  static
  void
  ensure_replay_signatures_entry(Entry &root_,
                                 u32   &next_id_,
                                 u32    total_blocks_)
  {
    Entry *entry;

    entry = find_signatures_entry(root_);
    if(entry != nullptr)
      return;

    entry = &add_root_child(root_,"signatures");
    setup_signatures_entry(*entry);
    entry->unique_identifier = next_id_++;
    entry->start_block = std::max(total_blocks_,max_allocated_block(root_));
    entry->avatar_list = {entry->start_block};
  }

  static
  void
  normalize_replay_romtags_entry(Entry &root_)
  {
    Entry *entry = find_root_child(root_,"rom_tags");

    if(entry == nullptr)
      throw Error("layout is missing the synthetic rom_tags entry");

    // The boot ROM reads the authoritative ROMTag table from block 1, but
    // some retail layouts (Eye of Typhoon is one) expose a separate, stale
    // mastering-side /rom_tags file at an ordinary filesystem avatar. Unpack
    // necessarily records that directory avatar. Pack regenerates the boot
    // table, so replay must normalize this synthetic entry to block 1 instead
    // of rejecting an otherwise valid retail layout or preserving stale data.
    entry->block_count = 1;
    entry->start_block = 1;
    entry->avatar_list = {1};
  }

  static
  std::vector<u32>
  allocated_avatars(const Entry &entry_)
  {
    if(!entry_.avatar_list.empty())
      return entry_.avatar_list;
    if(entry_.block_count > 0)
      return {entry_.start_block};

    return {};
  }

  static
  void
  validate_special_placement(const Entry           &entry_,
                             const fs::path        &entry_path_,
                             const std::vector<u32> &avatars_)
  {
    std::string key;

    key = special_key(entry_);
    if(key.empty())
      return;

    if(key == "disc label")
      {
        if((entry_.block_count != 1) || avatars_.empty())
          throw Error("layout cannot resize special file: " +
                      display_path(entry_path_));
        if(avatars_[0] != 0)
          throw Error("layout cannot relocate Disc label; it must use block 0");
      }
    else if(key == "rom_tags")
      {
        if((entry_.block_count > 1) || avatars_.empty())
          throw Error("layout cannot resize special file: " +
                      display_path(entry_path_));
        if(avatars_[0] != 1)
          throw Error("layout cannot relocate rom_tags; it must use block 1");
      }
  }

  static
  void
  add_allocated_range(std::vector<AllocatedRange> &ranges_,
                      u64                         start_block_,
                      u64                         block_count_,
                      const std::string          &label_,
                      const std::string          &special_key_,
                      bool                        implicit_)
  {
    u64 end_block;

    if(block_count_ == 0)
      return;

    end_block = start_block_ + block_count_;
    if((end_block < start_block_) || (end_block > std::numeric_limits<u32>::max()))
      throw Error("layout allocation is too large: " + label_);

    ranges_.push_back({start_block_,end_block,label_,special_key_,implicit_});
  }

  static
  void
  collect_allocated_ranges(const Entry                 &entry_,
                           const fs::path              &entry_path_,
                           std::vector<AllocatedRange> &ranges_)
  {
    std::string key;
    std::string label;
    std::vector<u32> avatars;

    key     = special_key(entry_);
    label   = display_path(entry_path_);
    avatars = allocated_avatars(entry_);

    validate_special_placement(entry_,entry_path_,avatars);

    // Original 3DO-packed images can contain zero-byte file records with a
    // stale avatar that aliases another file. They have no logical data, so
    // do not treat their block_count as an allocated range.
    if(!entry_.directory &&
       (entry_.kind == EntryKind::Normal) &&
       (entry_.byte_count == 0))
      return;

    for(auto avatar : avatars)
      add_allocated_range(ranges_,
                          avatar,
                          physical_block_count(entry_),
                          label,
                          key,
                          false);

    for(const auto &child : entry_.children)
      collect_allocated_ranges(*child,entry_path_ / child->name,ranges_);
  }

  static
  bool
  same_implicit_special_range(const AllocatedRange &lhs_,
                              const AllocatedRange &rhs_)
  {
    return ((lhs_.implicit != rhs_.implicit) &&
            !lhs_.special_key.empty() &&
            (lhs_.special_key == rhs_.special_key));
  }

  static
  void
  validate_no_block_overlaps(std::vector<AllocatedRange> &ranges_)
  {
    std::sort(ranges_.begin(),
              ranges_.end(),
              [](const AllocatedRange &lhs_,
                 const AllocatedRange &rhs_)
              {
                if(lhs_.start_block != rhs_.start_block)
                  return (lhs_.start_block < rhs_.start_block);
                return (lhs_.end_block < rhs_.end_block);
              });

    for(std::size_t i = 0; i < ranges_.size(); i++)
      {
        for(std::size_t j = i; j > 0; j--)
          {
            const auto &lhs = ranges_[j - 1];
            const auto &rhs = ranges_[i];

            if(lhs.end_block <= rhs.start_block)
              continue;
            if(same_implicit_special_range(lhs,rhs))
              continue;

            throw Error("layout block overlap: " +
                        lhs.label + " blocks " + range_string(lhs) +
                        " overlaps " +
                        rhs.label + " blocks " + range_string(rhs));
          }
      }
  }

  static
  void
  validate_layout_allocations(const Entry &root_)
  {
    std::vector<AllocatedRange> ranges;

    add_allocated_range(ranges,0,1,"Disc label","disc label",true);
    add_allocated_range(ranges,1,1,"rom_tags","rom_tags",true);
    collect_allocated_ranges(root_,fs::path(),ranges);
    validate_no_block_overlaps(ranges);
  }

  static
  void
  allocate_directory_blocks(Entry &entry_,
                            u32   &next_block_)
  {
    if(!entry_.directory)
      return;

    if(entry_.block_count > 0)
      {
        entry_.start_block = next_block_;
        entry_.avatar_list = {entry_.start_block};
        next_block_ = TDO::checked_add_u32(next_block_,
                                           entry_.block_count,
                                           "directory next_block accumulator");
      }

    for(auto &child : entry_.children)
      allocate_directory_blocks(*child,next_block_);
  }

  static
  u32
  bootstrap_allocation_order(const TDO::OperaPath &entry_path_)
  {
    if(opera_path_is(entry_path_,{"system","kernel","boot_code"}))
      return 1;
    if(opera_path_is(entry_path_,{"system","kernel","os_code"}))
      return 2;
    if(opera_path_is(entry_path_,{"system","kernel","misc_code"}))
      return 3;

    return 0;
  }

  static
  void
  allocate_file_blocks(Entry                &entry_,
                       const TDO::OperaPath &entry_path_,
                       u32                   allocation_order_,
                       u32                  &next_block_)
  {
    if(!entry_.directory)
      {
        switch(entry_.kind)
          {
          case EntryKind::DiscLabel:
          case EntryKind::ROMTags:
            return;
          case EntryKind::Normal:
          case EntryKind::Signatures:
            break;
          }

        if((bootstrap_allocation_order(entry_path_) == allocation_order_) &&
           entry_.avatar_list.empty() &&
           (entry_.block_count > 0))
          {
            entry_.start_block = next_block_;
            entry_.avatar_list = {entry_.start_block};
            next_block_ = TDO::checked_add_u32(next_block_,
                                               entry_.block_count,
                                               "file next_block accumulator");
          }
      }

    for(auto &child : entry_.children)
      allocate_file_blocks(*child,
                           entry_path_.child(child->name),
                           allocation_order_,
                           next_block_);
  }

  static
  void
  allocate_bootstrap_slot(Entry &root_,
                          u32    allocation_order_,
                          u32    slot_end_,
                          u32   &next_block_)
  {
    u32 start_block;

    start_block = next_block_;
    allocate_file_blocks(root_,TDO::OperaPath(),allocation_order_,next_block_);
    if(next_block_ != start_block)
      next_block_ = std::max(next_block_,slot_end_);
  }

  static
  u32
  allocate_blocks(Entry &root_)
  {
    u32 next_block;

    next_block = FIRST_FILE_BLOCK;
    // ROMTags occupy block 1. Place DIPIR's three payloads in their retail
    // slots, before directories and ordinary file data.
    allocate_bootstrap_slot(root_,1,RETAIL_OS_CODE_BLOCK,next_block);
    allocate_bootstrap_slot(root_,2,RETAIL_MISC_CODE_BLOCK,next_block);
    allocate_file_blocks(root_,TDO::OperaPath(),3,next_block);
    allocate_directory_blocks(root_,next_block);
    allocate_file_blocks(root_,TDO::OperaPath(),0,next_block);

    return next_block;
  }

  static
  fs::path
  canonicalize_for_containment(const fs::path &path_)
  {
    std::error_code ec;
    // Absolutize first so weakly_canonical operates on an absolute path
    // even when the input is a bare relative filename (e.g. `-o out.iso`).
    // libstdc++'s weakly_canonical preserves a relative input verbatim
    // when no on-disk prefix exists, which would let
    // validate_output_location's iterator-prefix check silently miss
    // containment violations (the relative output starts with "out.iso"
    // while the input canonicalizes to "/abs/path/...", and the loop
    // returns on the first segment mismatch).
    fs::path absolute = fs::absolute(path_,ec);
    if(ec || absolute.empty())
      throw Error("failed to absolutize path for containment check: " +
                  path_.string() +
                  (ec ? (": " + ec.message()) : std::string()));
    fs::path canonical = fs::weakly_canonical(absolute,ec);
    // Fail closed. Falling back to lexically_normal on the unresolved
    // path would let a symlinked input or an EACCES-on-traverse hide
    // input/output overlap from validate_output_location, and an empty
    // canonical_ would bypass the prefix check entirely (the loop runs
    // zero iterations and the function returns silently).
    if(ec || canonical.empty())
      throw Error("failed to canonicalize path for containment check: " +
                  path_.string() +
                  (ec ? (": " + ec.message()) : std::string()));
    return canonical;
  }

  static
  void
  validate_output_location(const fs::path &input_,
                           const fs::path &output_,
                           const bool      allow_equal_)
  {
    fs::path input_abs;
    fs::path output_abs;

    input_abs  = canonicalize_for_containment(input_);
    output_abs = canonicalize_for_containment(output_);

    auto input_it = input_abs.begin();
    auto output_it = output_abs.begin();
    while((input_it != input_abs.end()) && (output_it != output_abs.end()))
      {
        if(*input_it != *output_it)
          return;
        ++input_it;
        ++output_it;
      }

    if(input_it == input_abs.end())
      {
        if(allow_equal_ && (output_it == output_abs.end()))
          return;
        throw Error("output image cannot be inside the input directory");
      }
  }

  static
  fs::path
  layout_path_for(const Options::Pack &options_)
  {
    return options_.layout;
  }



  static
  void
  preflight_input_files(const Entry &entry_)
  {
    if(!entry_.directory &&
       (entry_.kind == EntryKind::Normal) &&
       !entry_.source_disc_image)
      {
        std::ifstream is;

        is.open(entry_.src_path,std::ios::binary);
        if(!is)
          throw Error("failed to open input file: " + entry_.src_path.string());
      }

    for(const auto &child : entry_.children)
      preflight_input_files(*child);
  }

  class StructureCallbacks final : public TDO::FSWalker::Callbacks
  {
  public:
    Error
    raw_entry(const TDO::OperaPath&,
              const std::string&,
              const TDO::DirectoryRecord&,
              const uint32_t,
              TDO::DevStream&)
    {
      return Error();
    }
  };

  static
  void
  verify_operafs_structure_file(const fs::path &path_)
  {
    StructureCallbacks callbacks;
    TDO::FileStream stream;

    stream.open(path_);

    TDO::FSWalker fsw(stream,callbacks);
    fsw.walk();
  }

  static
  void
  list_packed_file(const std::string          &filepath_,
                   const TDO::DirectoryRecord &record_)
  {
    char dir_char      = (record_.is_directory() ? 'd' : '-');
    char readonly_char = (record_.is_readonly() ? 'r' : '-');
    char for_fs_char   = (record_.is_for_fs() ? 'f' : '-');

    fmt::print("{}{}{} {:11} {:#010x} {:4s} {}\n",
               dir_char,
               readonly_char,
               for_fs_char,
               record_.byte_count,
               record_.unique_identifier,
               record_.type_str(),
               filepath_);
  }

  class PackListCallbacks final : public TDO::FSWalker::Callbacks
  {
  public:
    void
    begin()
    {
      fmt::print("Flags      Size         ID Type Filename\n");
    }

    void
    operator()(const std::filesystem::path &,
               const TDO::DirectoryHeader &,
               TDO::DevStream &)
    {
    }

    void
    operator()(const std::filesystem::path &filepath_,
               const TDO::DirectoryRecord  &record_,
               const uint32_t,
               TDO::DevStream &)
    {
      list_packed_file(filepath_.generic_string(),record_);
    }

    Error
    raw_entry(const TDO::OperaPath      &parent_,
              const std::string          &filename_,
              const TDO::DirectoryRecord &record_,
              const uint32_t,
              TDO::DevStream&)
    {
      list_packed_file(parent_.child(filename_).display(),record_);
      return Error();
    }

    Error
    invalid_filename(const std::filesystem::path &parent_,
                     const std::string           &filename_,
                     const TDO::DirectoryRecord  &record_,
                     const uint32_t,
                     const Error                 &,
                     TDO::DevStream&)
    {
      list_packed_file(TDO::display_path(parent_,filename_),record_);
      return Error();
    }
  };

  static
  void
  list_packed_image(const fs::path &path_)
  {
    TDO::FileStream stream;

    stream.open(path_);

    PackListCallbacks callbacks;
    TDO::FSWalker fsw(stream,callbacks);

    fmt::print("{}:\n  - Contents:\n",path_);
    fsw.walk();
  }

  static
  TDO::DiscManifest
  create_manifest(const Options::Pack &options_)
  {
    LayoutMap layout;
    TDO::DiscManifest manifest{};
    fs::path layout_path;
    u32 next_id;

    const fs::path &source_path =
      options_.source_image.empty() ? options_.input : options_.source_image;

    validate_output_location(source_path,
                             options_.output,
                             !options_.source_image.empty());
    if(options_.source_image.empty())
      reject_symlink_path(source_path);

    manifest.output = options_.output;
    manifest.disc_label = {};
    manifest.source_romtags = options_.source_romtags;
    manifest.disc_label.record_type = RECORD_STD_VOLUME;
    manifest.disc_label.volume_sync_bytes.fill(VOLUME_SYNC_BYTE);
    manifest.disc_label.volume_structure_version = VOLUME_STRUCTURE_OPERA_READONLY;
    manifest.disc_label.volume_flags = 0;
    if(options_.volume_commentary.size() > VOLUME_COM_LEN)
      throw Error("volume commentary is too long for OperaFS");
    memcpy(&manifest.disc_label.volume_commentary[0],
           options_.volume_commentary.data(),
           options_.volume_commentary.size());
    if(options_.volume_label.size() > VOLUME_ID_LEN)
      throw Error("volume label is too long for OperaFS");
    memcpy(&manifest.disc_label.volume_identifier[0],
           options_.volume_label.data(),
           options_.volume_label.size());
    manifest.disc_label.volume_block_size = TDO::BLOCK_SIZE;
    manifest.disc_label.root_directory_block_size = TDO::BLOCK_SIZE;
    manifest.total_blocks = 0;
    manifest.replay_layout = false;
    manifest.root.name = "";
    manifest.root.kind = EntryKind::Normal;
    manifest.root.directory = true;
    apply_pack_unique_identifiers(options_,manifest);
    manifest.root.type = DR_TYPE_DIRECTORY;
    manifest.root.flags = (DR_FLAG_IS_DIRECTORY |
                           DR_FLAG_IS_READONLY |
                           DR_FLAG_IS_FOR_FILESYSTEM);
    manifest.root.block_size = TDO::BLOCK_SIZE;
    manifest.root.byte_count = 0;
    manifest.root.block_count = 0;
    manifest.root.burst = 0;
    manifest.root.gap = 0;
    manifest.root.start_block = 0;
    manifest.root.record_file_offset = 0;
    manifest.root.record_size = 0;

    if(options_.source_image.empty())
      {
        layout_path = layout_path_for(options_);
        if(!layout_path.empty())
          layout = read_layout(layout_path,manifest);
      }

    if(options_.source_image.empty())
      read_directory(options_.input,manifest.root);
    else
      read_image(options_.source_image,manifest.root);
    validate_operafs_namespace(manifest.root,fs::path());
    add_or_replace_synthetic_entries(manifest.root,true);

    next_id = 2;
    assign_unique_identifiers(manifest.root,next_id);

    if(!layout_path.empty())
      {
        apply_layout(manifest.root,fs::path(),layout);
        apply_pack_unique_identifiers(options_,manifest,true);
        normalize_replay_romtags_entry(manifest.root);
        ensure_replay_signatures_entry(manifest.root,
                                       next_id,
                                       manifest.total_blocks);
      }

    validate_operafs_namespace(manifest.root,fs::path());

    if(manifest.replay_layout)
      {
        reserve_signatures_placeholder(manifest.root);
        manifest.total_blocks = std::max(manifest.total_blocks,
                                         max_allocated_block(manifest.root));
        // Refresh source sizes before signed-payload normalization. In
        // particular, an oversized BannerScreen is intentionally truncated to
        // its fixed payload extent and must not be rejected against the replayed
        // allocation before that normalization happens.
        refresh_replay_file_sizes(manifest.root,fs::path());
        if(options_.sign)
          reserve_signed_payload_storage(manifest.root,
                                         TDO::OperaPath(),
                                         true,
                                         options_.banner_romtag,
                                         manifest.source_romtags);
        validate_replay_file_capacities(manifest.root,fs::path());
        validate_layout_allocations(manifest.root);
      }
    else
      {
        if(options_.sign)
          reserve_signed_payload_storage(manifest.root,
                                         TDO::OperaPath(),
                                         false,
                                         options_.banner_romtag,
                                         manifest.source_romtags);
        compute_directory_sizes(manifest.root);
        reserve_signatures_placeholder(manifest.root);
        manifest.total_blocks = allocate_blocks(manifest.root);
      }

    return manifest;
  }

  static
  void
  count_manifest_entries(const TDO::DiscManifestEntry &entry_,
                         u64                          &file_count_,
                         u64                          &dir_count_)
  {
    for(const auto &child : entry_.children)
      {
        if(child->kind != EntryKind::Normal)
          continue;
        if(child->directory)
          dir_count_++;
        else
          file_count_++;
        count_manifest_entries(*child,file_count_,dir_count_);
      }
  }

  static
  void
  print_pack_summary(const Options::Pack &options_,
                     const u64            file_count_,
                     const u64            dir_count_)
  {
    const fs::path &input = (options_.summary_input.empty() ?
                             options_.input :
                             options_.summary_input);

    fmt::print("{}: packing {} file(s), {} director(ies) -> {}\n",
               input.generic_string(),
               file_count_,
               dir_count_,
               options_.output.generic_string());
  }
}

namespace Subcmd
{
  void
  pack(const Options::Pack &options_)
  {
    fs::path output_path;
    fs::path temp_output_path;
    TDO::DiscManifest manifest;

    try
      {
        manifest = create_manifest(options_);
        preflight_input_files(manifest.root);
      }
    catch(const std::exception &e)
      {
        throw Error(e.what());
      }

    {
      u64 file_count;
      u64 dir_count;

      file_count = 0;
      dir_count  = 0;
      count_manifest_entries(manifest.root,file_count,dir_count);

      if(!options_.verbose)
        print_pack_summary(options_,file_count,dir_count);

      if(options_.dry_run)
        {
          fmt::print("{}:\n"
                     "  - dry run: true\n"
                     "  - files: {}\n"
                     "  - directories: {}\n"
                     "  - total blocks: {}\n"
                     "  - total bytes: {}\n",
                     options_.output,
                     file_count,
                     dir_count,
                     manifest.total_blocks,
                     static_cast<u64>(manifest.total_blocks) * TDO::BLOCK_SIZE);
          return;
        }
    }

    output_path = manifest.output;
    try
      {
        temp_output_path = temp_path_for(output_path);
        manifest.output = temp_output_path;
      }
    catch(const std::exception &e)
      {
        throw Error(e.what());
      }

    try
      {
        TDO::pack_disc_image(manifest);

        const bool recreate_layout_specials = (manifest.replay_layout &&
                                               options_.sign);
        if(options_.mark)
          {
            TDO::mark_disc_image(temp_output_path,
                                 (options_.sign ?
                                  "packed and signed" :
                                  "packed"),
                                 options_.verbose);
          }

        if(!options_.sign)
          {
            TDO::recreate_layout_special_files(temp_output_path,
                                               false,
                                               false,
                                               options_.banner_romtag,
                                               options_.billstuff_romtag,
                                               manifest.source_romtags,
                                               options_.verbose,
                                               options_.arcade);
          }

        if(recreate_layout_specials)
          {
            // First preserve the layout-defined filesystem and allocations,
            // then regenerate the retail ROMTags and signatures in place.
            TDO::recreate_layout_special_files(temp_output_path,
                                               true,
                                               false,
                                               options_.banner_romtag,
                                               options_.billstuff_romtag,
                                               manifest.source_romtags,
                                               options_.verbose,
                                               options_.arcade);
          }

        if(options_.sign && !recreate_layout_specials)
          {
            TDO::sign_disc_image(temp_output_path,
                                 false,
                                 true,
                                 options_.banner_romtag,
                                 options_.billstuff_romtag,
                                 manifest.source_romtags,
                                 options_.verbose,
                                 options_.arcade);
          }

        if(options_.sign)
          {
            Options::Verify verify_opts{};

            verify_opts.filepaths.emplace_back(temp_output_path);
            verify_opts.verbose = options_.verbose;
            verify_opts.internal = true;
            verify_opts.arcade = options_.arcade;

            if(options_.verbose)
              fmt::print("{}:\n  - Verifying signed image\n",temp_output_path);

            const int code = Subcmd::verify(verify_opts);
            if(code != 0)
              throw Error("verification failed",code);
          }
        else
          {
            if(options_.verbose)
              fmt::print("{}:\n  - Verifying OperaFS structure\n",temp_output_path);

            verify_operafs_structure_file(temp_output_path);
          }

        if(options_.verbose)
          list_packed_image(temp_output_path);

        fs::rename(temp_output_path,output_path);

        if(!options_.verbose)
          {
            fmt::print("{}: packed{} ({} blocks, {} bytes){}\n",
                       output_path.generic_string(),
                       (options_.sign ? " and signed" : ""),
                       manifest.total_blocks,
                       static_cast<u64>(manifest.total_blocks) * TDO::BLOCK_SIZE,
                       manifest.replay_layout ? ", from layout" : "");
          }
      }
    catch(const std::exception &e)
      {
        std::error_code ec;

        fs::remove(temp_output_path,ec);
        throw;
      }
  }
}
