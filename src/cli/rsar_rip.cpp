// SPDX-License-Identifier: MIT

// hsfrip's rips of Wii sound archives (see rsar_rip.h).

#include "cli/rsar_rip.h"

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "ntdlib/rip/skip.h"
#include "ntdlib/rsar/cut.h"
#include "ntdlib/rsar/formats.h"
#include "ntdlib/rsar/music.h"
#include "ntdlib/rvl/snd/rsar_options.h"
#include "xsflib/binary.h"
#include "xsflib/cli/length_analysis.h"
#include "xsflib/cli/rip.h"
#include "xsflib/psf/psf.h"

#include "cli/game_settings.h"
#include "game/game.h"
#include "hsf/format.h"
#include "rip/nw4r_rip.h"
#include "rip/rip.h"

namespace hsf::cli
{

namespace
{

namespace fs = std::filesystem;

// The SDK version of Skyward Sword HD's sdk, NintendoSDK 11.4.0, for a version 3 descriptor.
constexpr uint32_t kSkywardSwordSdk = 110400;

// What a Wii sound archive contains, such as "RSAR, 790 sequences (61 music), 2 wave sounds, 3412 streams".
std::string DescribeRsar(const ntdlib::rsar::SoundArchive& archive)
{
    std::size_t sequences = 0;
    std::size_t music = 0;
    std::size_t waves = 0;
    std::size_t streams = 0;
    const std::vector<ntdlib::rsar::SoundInfo>& sounds = archive.Sounds();
    for (std::size_t i = 0; i < sounds.size(); i++)
    {
        sequences += sounds[i].type == ntdlib::rsar::SoundType::kSequence ? 1 : 0;
        music += ntdlib::rsar::IsMusic(archive, static_cast<uint32_t>(i)) ? 1 : 0;
        waves += sounds[i].type == ntdlib::rsar::SoundType::kWaveSound ? 1 : 0;
        streams += sounds[i].type == ntdlib::rsar::SoundType::kStream ? 1 : 0;
    }

    return "RSAR, " + std::to_string(sequences) + " sequences (" + std::to_string(music) + " music), " +
           std::to_string(waves) + " wave sounds, " + std::to_string(streams) + " streams";
}

// The part of `archive` that the sequences of `jobs` play. Nothing after an error message about the archive at
// `source`.
std::optional<std::vector<uint8_t>> SequenceData(const ntdlib::rsar::SoundArchive& archive,
                                                 const std::vector<hsf::rip::Nw4rJob>& jobs, const char* source)
{
    std::vector<uint32_t> indices;
    for (const hsf::rip::Nw4rJob& job : jobs)
    {
        indices.push_back(job.index);
    }

    try
    {
        return ntdlib::rsar::KeepSequenceData(archive, indices, ntdlib::rvl::snd::kRsarOptions);
    }
    catch (const xsflib::FormatError& e)
    {
        std::fprintf(stderr, "error: %s: %s\n", source, e.what());
        return std::nullopt;
    }
}

} // namespace

RsarRip RipRsar(FileChunk rsar, const std::string& game_name, const fs::path& out_dir, const Options& o,
                xsflib::cli::FileNameRegistries& registries)
{
    const std::string path = rsar.path;
    const char* source = path.c_str();
    std::optional<ntdlib::rsar::SoundArchive> loaded;
    try
    {
        loaded.emplace(ntdlib::rsar::SoundArchive::Load(std::move(rsar.data), ntdlib::rvl::snd::kRsarOptions));
    }
    catch (const xsflib::FormatError& e)
    {
        std::fprintf(stderr, "error: %s: %s\n", source, e.what());
        return {.exit_code = 1};
    }

    const ntdlib::rsar::SoundArchive& archive = *loaded;
    if (o.list)
    {
        std::fprintf(xsflib::cli::Output(), "  %s: %s\n", source, DescribeRsar(archive).c_str());
        return {};
    }

    std::fprintf(xsflib::cli::Progress(),
                 "%s: %s; NW4R SND on Skyward Sword HD's layer, with the game's reverbs on the aux buses\n", source,
                 DescribeRsar(archive).c_str());
    if (o.voices > 0 || !o.effects)
    {
        std::fprintf(stderr,
                     "warning: %s: --voices and --no-effects don't apply to a Wii sound archive; it plays with the "
                     "game's voices and reverbs\n",
                     source);
    }

    std::vector<hsf::rip::Nw4rJob> jobs = hsf::rip::SelectNw4rSounds(archive, o.only, o.bgm);
    if (jobs.empty())
    {
        return {.exit_code = !o.only_text.empty() || o.bgm ? ntdlib::rip::NoSoundMatches(o.only_text, o.bgm) : 0};
    }

    const auto sounds = [](const hsf::rip::Nw4rJob& job)
    {
        return std::vector<uint32_t>{job.index};
    };
    const auto missing_data = [&archive](uint32_t sound)
    {
        return ntdlib::rsar::MissingData(archive, sound);
    };
    const std::size_t missing = ntdlib::rip::SkipIncomplete(jobs, archive, sounds, missing_data);
    const hsf::ArchiveDescriptor descriptor = hsf::ArchiveDescriptor::Nw4r(hsf::Nw4rSettings{}, path, kSkywardSwordSdk);
    std::size_t silent = 0;
    if (o.lengths)
    {
        const auto analyze = [&archive, &descriptor](hsf::rip::Nw4rJob& job)
        {
            const xsflib::rip::Limit limit =
                ntdlib::rsar::IsMusic(archive, job.index) ? xsflib::rip::Limit::kLong : xsflib::rip::Limit::kDefault;
            job.timing = hsf::rip::AnalyzeNw4rLength(archive, descriptor.nw4r, job.index, limit);
            return true;
        };
        xsflib::cli::AnalyzeLengths(jobs, o.jobs, analyze);
        silent = xsflib::cli::SkipSilent(jobs);
    }

    RsarRip ripped;
    ripped.skipped =
        xsflib::cli::SkippedText({{missing, xsflib::cli::kDataMissing}, {silent, xsflib::cli::kNoSound}}, "sound");
    if (jobs.empty())
    {
        return ripped;
    }

    // The library contains the part of the archive that the sequences play.
    FileChunk kept;
    kept.path = path;
    std::optional<std::vector<uint8_t>> data = SequenceData(archive, jobs, source);
    if (!data)
    {
        return {.exit_code = 1};
    }

    kept.data = std::move(*data);

    const auto build_library = [&kept, &descriptor](const xsflib::psf::Tags& common)
    {
        return hsf::rip::BuildNw4rLibrary(kept, descriptor, common);
    };
    const auto build_mini = [](const hsf::rip::Nw4rJob& job, const std::string& lib_name, const xsflib::psf::Tags& tags)
    {
        return hsf::rip::BuildNw4rMini(job, lib_name, tags);
    };

    const int written = WriteRip(path, game_name, jobs, out_dir, o, registries, build_library, build_mini);
    if (written < 0)
    {
        return {.exit_code = 1};
    }

    ripped.minis = static_cast<std::size_t>(written);

    return ripped;
}

int RipRsarGame(const std::string& input, const hsf::game::GameFiles& game, const std::vector<std::string>& archives,
                const fs::path& out_dir, const Options& o, xsflib::cli::FileNameRegistries& registries)
{
    if (RefuseMissingArchive(archives, o))
    {
        return 1;
    }

    if (o.list)
    {
        std::fprintf(xsflib::cli::Output(), "%s: %zu files, %zu Wii sound archive%s\n", input.c_str(),
                     game.files.size(), archives.size(), archives.size() == 1 ? "" : "s");
    }

    const std::string game_name = o.game_name.empty() ? game.name : o.game_name;
    int result = 0;
    std::size_t minis = 0;
    for (const std::string& path : archives)
    {
        if (!o.only_archive.empty() && path != o.only_archive)
        {
            continue;
        }

        FileChunk rsar;
        rsar.path = path;
        if (!game.read_file(path, rsar.data))
        {
            std::fprintf(stderr, "error: %s: can't read it\n", path.c_str());
            result = 1;
            continue;
        }

        if (!hsf::rip::IsRsar(rsar.data))
        {
            std::fprintf(xsflib::cli::Progress(), "skipped %s: it isn't a Wii sound archive\n", path.c_str());
            continue;
        }

        const RsarRip ripped = RipRsar(std::move(rsar), game_name, out_dir, o, registries);
        if (ripped.exit_code != 0)
        {
            result = ripped.exit_code;
            continue;
        }

        if (!o.list)
        {
            std::fprintf(xsflib::cli::Progress(), "%s\n",
                         xsflib::cli::RipSummary(path, ripped.minis, kMiniWord, ripped.skipped).c_str());
            minis += ripped.minis;
        }
    }

    if (!o.list)
    {
        xsflib::cli::ReportRip(input, out_dir, minis, kMiniWord, "");
    }

    return result;
}

} // namespace hsf::cli
