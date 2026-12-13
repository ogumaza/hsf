// SPDX-License-Identifier: MIT

// HSF player core: loads an .hsflib and .minihsf set and produces its audio. A set of version 1 plays on ntdlib's model
// of the SDK's sound library (nn::atk) and of the console's audio renderer. A set of version 2 plays on ntdlib's model
// of JAudio: of JAudio2 with library 1, of JAudio1 with library 2 and of the C JAudio with library 3. A set of version
// 3 plays on ntdlib's model of NW4R SND, on Skyward Sword HD's layer over the renderer. Portable C++ with no platform
// audio or UI. The CLI renderer, the foobar2000 component and the XMPlay plugin use it.

#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "xsflib/player/archive_source.h"
#include "xsflib/player/playback.h"
#include "xsflib/player/player.h"

#include "hsf/format.h"

namespace hsf
{

// The player. Loading, starting, rendering, the state and the tags' length, fade and volume come from xsflib's
// PlayerBase, and archive mode's steps from its ArchiveSource. Start starts the sound on the model, with the set's
// effects on the aux buses. It can be called again to restart from the beginning. The first Start moves the bytes of
// the sound archive and the group files out of the set and into the source's archive. A large archive is then kept
// once. The sound has finished once the sequence has ended, no channel sounds and a frame's output was silent. The
// effects have then died away too. FinishedFrame gives the frame count at the end of that frame. The player takes
// snapshots of the nn::atk model, of NW4R SND's model and of the models of JAudio2 and JAudio1. xsflib's Playback
// seeks with them. It takes none of the model of the C JAudio: Playback then seeks back by playing from the start.
class Player : public xsflib::player::PlayerBase<Player, LoadedSet>
{
public:
    // The source's part of a snapshot: the model's state between frames. A snapshot can only be restored to the player
    // that took it, before its next Start, with the audio that the player had rendered but not returned yet.
    struct SourceSnapshot;
    using Snapshot = xsflib::player::Snapshot<SourceSnapshot>;

    // The rate players report: 48,000 Hz.
    static constexpr int kSampleRate = kPlayerSampleRate;

    // The length tags of a rip count from its first sound: the first sample that isn't 0.
    static constexpr xsflib::player::LengthOrigin kLengthOrigin = xsflib::player::LengthOrigin::kFirstSound;

    Player();
    Player(const Player&) = delete;
    Player& operator=(const Player&) = delete;
    ~Player();

private:
    friend class xsflib::player::PlayerBase<Player, LoadedSet>;

    // Archive mode's steps on ntdlib's model (xsflib::player::ArchiveSource), and on the models of JAudio2, JAudio1 and
    // the C JAudio.
    struct SourceTraits;
    using Source = xsflib::player::ArchiveSource<SourceTraits>;
    struct JaudioTraits;
    using JaudioSource = xsflib::player::ArchiveSource<JaudioTraits>;
    struct Jaudio1Traits;
    using Jaudio1Source = xsflib::player::ArchiveSource<Jaudio1Traits>;
    struct JacTraits;
    using JacSource = xsflib::player::ArchiveSource<JacTraits>;
    struct Nw4rTraits;
    using Nw4rSource = xsflib::player::ArchiveSource<Nw4rTraits>;

    static constexpr const char* kNotPlayable = "no archive descriptor";
    static constexpr const char* kStartFailure = "the sound couldn't start: ";
    static constexpr const char* kStepFailure = "the model failed: ";

    static std::optional<std::string> LoadFile(const std::string& path, const FileReader& reader, LoadedSet& set)
    {
        return LoadSet(path, reader, set);
    }

    // Drops the sources, with the archives that they keep for restarts.
    void Unload();

    // Whether the set plays on the model of JAudio: its descriptor has version 2. Jaudio1: whether it plays on the
    // model of JAudio1, with library 2. Jac: whether it plays on the model of the C JAudio, with library 3.
    bool Jaudio() const;
    bool Jaudio1() const;
    bool Jac() const;

    // Whether the set plays on the model of NW4R SND: its descriptor has version 3.
    bool Nw4r() const;

    bool Playable() const
    {
        return set_.archive.has_value();
    }

    bool StartSource();
    bool RunStep();
    bool Finished() const;

    std::vector<int16_t>& Output()
    {
        return output_;
    }

    std::shared_ptr<const SourceSnapshot> SaveSource(const SourceSnapshot* previous);
    bool CanRestore(const SourceSnapshot* source) const;
    void RestoreSource(const SourceSnapshot& source);

    std::unique_ptr<Source> source_;         // the model, and the archive that it keeps for restarts
    std::unique_ptr<JaudioSource> jaudio_;   // the same for a set of version 2
    std::unique_ptr<Jaudio1Source> jaudio1_; // the same for a set of library 2
    std::unique_ptr<JacSource> jac_;         // the same for a set of library 3
    std::unique_ptr<Nw4rSource> nw4r_;       // the same for a set of version 3
    std::vector<int16_t> output_;            // samples produced and not dropped yet
};

// Playback with length, fade, volume and seeking, and its options (xsflib::player).
using Playback = xsflib::player::Playback<Player>;
using PlaybackOptions = xsflib::player::PlaybackOptions<Player>;

} // namespace hsf
