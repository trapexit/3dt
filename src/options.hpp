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

#include "tdo_romtag.hpp"

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

struct Options
{
public:
  typedef std::filesystem::path Path;
  typedef std::vector<Path>     PathVec;

public:
  struct List
  {
    Path filepath;
    Path prefix_filter;
    std::string format;
  };

  struct Info
  {
    PathVec     filepaths;
    std::string format;
  };

  struct Identify
  {
    PathVec     filepaths;
    std::string format;
  };

  struct Unpack
  {
    PathVec     filepaths;
    Path        output;
    Path        layout;
    std::string format;
    bool        include_metadata = true;
    bool        include_system = true;
    bool        include_executables = true;
    bool        only_assets = false;
  };

  struct Pack
  {
    Path        input;
    Path        summary_input;
    // Internal repack source. Empty for the public directory pack command.
    Path        source_image;
    Path        output;
    Path        layout;
    std::string volume_commentary;
    std::string volume_label;
    bool        banner_romtag = true;
    bool        billstuff_romtag = false;
    bool        dry_run = false;
    bool        mark = true;
    bool        sign = true;
    // Sign with the American Laser Games arcade BIOS key set instead of the
    // retail 3DO/APP keys. The arcade BIOS checks system components and the
    // boot code against its own key pair.
    bool        arcade = false;
    bool        unsigned_image = false;
    bool        root_unique_identifier_set = false;
    bool        volume_unique_identifier_set = false;
    uint32_t    root_unique_identifier = 0;
    uint32_t    volume_unique_identifier = 0;
    // Repack supplies the source table so regenerated entries retain its
    // authoritative signed extents and version/revision fields. Layout replay
    // obtains the same metadata from layout.json when this is empty.
    TDO::ROMTagVec source_romtags;
    bool        verbose = false;
  };

  struct Repack
  {
    PathVec     filepaths;
    Path        output;
    bool        banner_romtag = true;
    bool        billstuff_romtag = false;
    bool        mark = true;
    bool        sign = true;
    bool        arcade = false;
    bool        unsigned_image = false;
    bool        verbose = false;
  };

  struct Rename
  {
    PathVec filepaths;
    bool    take_first;
  };

  struct ToISO
  {
    Path input;
    Path output;
    bool force = false;
  };

  struct ROMTags
  {
    PathVec     filepaths;
    std::string format;
  };
  struct KeysProbe
  {
    PathVec filepaths;
  };

  struct Verify
  {
    PathVec     filepaths;
    std::string format = "human";
    bool        quiet = false;
    bool        verbose = false;
    bool        internal = false;
    // Verify disc-label/ROMTag/boot signatures against the arcade BIOS key
    // set instead of the retail keys.
    bool        arcade = false;
  };

  struct Sign
  {
    PathVec  filepaths;
    Path     output;
    bool     banner_romtag = true;
    bool     billstuff_romtag = false;
    bool     force = false;
    bool     mark = true;
    bool        arcade = false;
    bool     verbose = false;
  };

  struct SignFile
  {
    PathVec     filepaths;
    Path        signature_output;
    std::string key_name;
    bool        append = false;
    bool        replace = false;
    bool        verify = false;
    bool        write = false;
  };

  // DecryptFile is a Windows macro (::sigh::)
  struct DecFile
  {
    PathVec     filepaths;
  };

  // EncryptFile is a Windows macro (::sigh::)
  struct EncFile
  {
    PathVec     filepaths;
  };

  List     list        = {};
  Info     info        = {};
  Identify identify    = {};
  Unpack   unpack      = {};
  Pack     pack        = {};
  Repack   repack      = {};
  Rename   rename      = {};
  ToISO    to_iso      = {};
  ROMTags  romtags     = {};
  KeysProbe keysprobe = {};
  Verify   verify      = {};
  Sign     sign        = {};
  SignFile signfile    = {};
  DecFile  decryptfile = {};
  EncFile  encryptfile = {};
};
