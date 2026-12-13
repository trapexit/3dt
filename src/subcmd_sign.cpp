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

#include "subcmd.hpp"
#include "tdo_disc_signer.hpp"

#include "fmt.hpp"
#include "options.hpp"
#include "temp_path.hpp"
#include "types_ints.h"

#include <filesystem>
#include <stdexcept>
#include <string>

namespace fs = std::filesystem;

namespace
{
  static
  void
  verify_signed_image(const fs::path     &path_,
                      const Options::Sign &opts_)
  {
    Options::Verify verify_opts{};

    verify_opts.filepaths.emplace_back(path_);
    verify_opts.verbose = opts_.verbose;
    verify_opts.internal = true;
    verify_opts.arcade = opts_.arcade;
    const int code = Subcmd::verify(verify_opts);
    if(code != 0)
      throw Error("verification failed",code);
  }



  static
  void
  sign_one(const fs::path     &input_,
           const fs::path     &target_,
           const Options::Sign &opts_)
  {
    fs::path temp_path;

    if(!opts_.output.empty() && fs::exists(target_))
      throw Error("output already exists: " + target_.string());

    temp_path = temp_path_for(target_);
    try
      {
        fs::copy_file(input_,temp_path,fs::copy_options::none);

        TDO::sign_disc_image(temp_path,
                             opts_.mark,
                             !opts_.force,
                             opts_.banner_romtag,
                             opts_.billstuff_romtag,
                             {},
                             opts_.verbose,
                             opts_.arcade);

        verify_signed_image(temp_path,opts_);

        fs::rename(temp_path,target_);
      }
    catch(...)
      {
        std::error_code ec;

        fs::remove(temp_path,ec);
        throw;
      }
  }
}

namespace Subcmd
{
  void
  sign(const Options::Sign &opts_)
  {
    bool failed;

    failed = false;
    if(!opts_.output.empty() && (opts_.filepaths.size() != 1))
      throw Error("--output requires exactly one input image");

    for(const auto &filepath : opts_.filepaths)
      {
        fs::path target;

        target = opts_.output.empty() ? filepath : opts_.output;
        try
          {
            sign_one(filepath,target,opts_);
            if(!opts_.verbose)
              fmt::print("{}: signed\n",target.generic_string());
          }
        catch(const std::exception &e)
          {
            const char *what = e.what();
            if((what != nullptr) && (what[0] != '\0'))
              fmt::print(stderr,"3dt: {} - {}\n",what,filepath);
            else
              fmt::print(stderr,"3dt: signing failed - {}\n",filepath);
            failed = true;
          }
      }

    if(failed)
      throw Error("signing failed");
  }
}
