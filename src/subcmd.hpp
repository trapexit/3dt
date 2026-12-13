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

#include "options.hpp"

namespace Subcmd
{
  void version();
  void info(const Options::Info &options);
  void list(const Options::List &options);
  void identify(const Options::Identify &options);
  void unpack(const Options::Unpack &options);
  void pack(const Options::Pack &options);
  void repack(const Options::Repack &options);
  void rename(const Options::Rename &options);
  void to_iso(const Options::ToISO &options);
  void romtags(const Options::ROMTags &options);
  void keys_probe(const Options::KeysProbe &options);
  int verify(const Options::Verify &options);
  void sign(const Options::Sign &options);
  void sign_file(const Options::SignFile &);
  void decrypt_file(const Options::DecFile &);
  void encrypt_file(const Options::EncFile &);
}
