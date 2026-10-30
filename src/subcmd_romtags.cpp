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

#include "options.hpp"
#include "tdo_romtag.hpp"
#include "tdo_file_stream.hpp"

#include "fmt.hpp"
#include "CSVWriter.h"

#include <array>


static
void
print_romtags_csv_header(void)
{
  CSVWriter csv(",");

  csv.newRow();
  csv << "File"
      << "SubSysType"
      << "Type"
      << "TypeName"
      << "Version"
      << "Revision"
      << "Flags"
      << "TypeSpecific"
      << "Offset"
      << "Size"
      << "Reserved1"
      << "Reserved2"
      << "Reserved3[0]"
      << "Reserved3[1]"
      << "Reserved3[2]"
      << "Reserved3[3]";
  fmt::print("{}\n",csv.toString());
}

static
void
romtags_csv(const std::filesystem::path &filepath_,
            TDO::DevStream              &stream_)
{
  TDO::ROMTagVec tags;
  CSVWriter csv(",");

  tags = stream_.romtags();
  for(const auto &tag : tags)
    {
      csv.newRow();
      csv << filepath_.string()
          << fmt::format("{:#04x}",tag.sub_systype)
          << fmt::format("{:#04x}",tag.type)
          << fmt::format("{}",tag.type_str())
          << fmt::format("{}",tag.version)
          << fmt::format("{}",tag.revision)
          << fmt::format("{:x}",tag.flags)
          << fmt::format("{}",tag.type_specific)
          << fmt::format("{}",tag.offset)
          << fmt::format("{}",tag.size)
          << fmt::format("{:#04x}",tag.reserved1)
          << fmt::format("{:#04x}",tag.reserved2)
          << fmt::format("{:#010x}",tag.reserved3[0])
          << fmt::format("{:#010x}",tag.reserved3[1])
          << fmt::format("{:#010x}",tag.reserved3[2])
          << fmt::format("{:#010x}",tag.reserved3[3]);
    }

  fmt::print("{}\n",csv.toString());
}

static
void
romtags_human(const std::filesystem::path &filepath_,
               TDO::DevStream              &stream_)
{
  TDO::ROMTagVec tags;

  tags = stream_.romtags();
  fmt::print("{}:\n", filepath_.filename());
  for(const auto &tag : tags)
    {
       fmt::print("  - Offset:      {}\n"
                  "    SubSysType:  {:#04x}\n"
                  "    Type:        {:#04x} ({})\n"
                  "    Version:     {}\n"
                  "    Revision:    {}\n"
                  "    Flags:       {:#x}\n"
                  "    TypeSpec:    {}\n"
                  "    Size:        {}\n"
                  "    Reserved1:   {:#04x}\n"
                  "    Reserved2:   {:#04x}\n"
                  "    Reserved3[0]: {:#010x}\n"
                  "    Reserved3[1]: {:#010x}\n"
                  "    Reserved3[2]: {:#010x}\n"
                  "    Reserved3[3]: {:#010x}\n",
                  tag.offset,
                  tag.sub_systype,
                  tag.type,
                  tag.type_str(),
                  tag.version,
                  tag.revision,
                  tag.flags,
                  tag.type_specific,
                  tag.size,
                  tag.reserved1,
                  tag.reserved2,
                  tag.reserved3[0],
                  tag.reserved3[1],
                  tag.reserved3[2],
                  tag.reserved3[3]);
    }
}

void
Subcmd::romtags(const Options::ROMTags &opts_)
{
  bool failed;
  bool printed_header = false;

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

          if(opts_.format == "csv")
            {
              if(printed_header == false)
                {
                  print_romtags_csv_header();
                  printed_header = true;
                }
              romtags_csv(filepath,stream);
            }
          else
            {
              romtags_human(filepath,stream);
            }
        }
      catch(const std::exception &e)
        {
          fmt::print(stderr,"3dt: {} - {}\n",e.what(),filepath);
          failed = true;
        }
    }

  if(failed)
    throw Error("romtags failed");
}
