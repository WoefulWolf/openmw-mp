#include "presentation.hpp"

#include <components/debug/debuglog.hpp>
#include <components/esm3/loadcell.hpp>
#include <components/esm3/loadscpt.hpp>
#include <components/misc/strings/lower.hpp>
#include <components/misc/resourcehelpers.hpp>
#include <components/vfs/manager.hpp>

#include <iterator>
#include <regex>

#include "../openmw/mwbase/environment.hpp"
#include "../openmw/mwbase/world.hpp"
#include "../openmw/mwmechanics/actorutil.hpp"
#include "../openmw/mwworld/cellstore.hpp"
#include "../openmw/mwworld/esmstore.hpp"
#include "../openmw/mwworld/class.hpp"
#include "../openmw/mwworld/ptr.hpp"
#include "../openmw/mwworld/worldmodel.hpp"

namespace OMWServer
{
    void Presentation::setCapturing(bool capturing)
    {
        std::lock_guard lock(mMutex);
        mCapturing = capturing;
    }

    bool Presentation::isCapturing() const
    {
        std::lock_guard lock(mMutex);
        return mCapturing;
    }

    void Presentation::add(Sound sound)
    {
        std::lock_guard lock(mMutex);
        if (mCapturing || MWMechanics::soundsPresented())
            mSounds.push_back(std::move(sound));
    }

    void Presentation::add(Effect effect)
    {
        std::lock_guard lock(mMutex);
        if (mCapturing)
            mEffects.push_back(std::move(effect));
    }

    void Presentation::add(ObjectEffect effect)
    {
        std::lock_guard lock(mMutex);
        if (mCapturing || effect.mRemove)
            mObjectEffects.push_back(std::move(effect));
    }

    void Presentation::take(
        std::vector<Sound>& sounds, std::vector<Effect>& effects, std::vector<ObjectEffect>& objectEffects)
    {
        std::lock_guard lock(mMutex);
        sounds = std::move(mSounds);
        effects = std::move(mEffects);
        objectEffects = std::move(mObjectEffects);
        mSounds.clear();
        mEffects.clear();
        mObjectEffects.clear();
    }

    void Presentation::startLoop(Loop loop)
    {
        std::lock_guard lock(mMutex);
        for (const Loop& playing : mLoops)
            if (playing.mObject == loop.mObject && playing.mSound == loop.mSound && playing.mFile == loop.mFile)
                return;
        mLoops.push_back(std::move(loop));
    }

    void Presentation::stopLoops(const ESM::RefNum& object, const ESM::RefId& sound, std::string_view file)
    {
        std::lock_guard lock(mMutex);
        const bool all = sound.empty() && file.empty();
        std::erase_if(mLoops, [&](const Loop& loop) {
            return loop.mObject == object && (all || (loop.mSound == sound && loop.mFile == file));
        });
    }

    bool Presentation::isLooping(const ESM::RefNum& object, const ESM::RefId& sound, std::string_view file) const
    {
        std::lock_guard lock(mMutex);
        for (const Loop& loop : mLoops)
            if (loop.mObject == object && loop.mSound == sound && loop.mFile == file)
                return true;
        return false;
    }

    std::vector<Presentation::Loop> Presentation::loops() const
    {
        std::lock_guard lock(mMutex);
        return mLoops;
    }

    ServerSoundManager::ServerSoundManager(const VFS::Manager* vfs, Presentation& presentation)
        : MWSound::SoundManager(vfs, false)
        , mPresentation(presentation)
        , mVFS(vfs)
    {
    }

    namespace
    {
        std::uint32_t littleEndian32(const std::string& data, std::size_t at)
        {
            std::uint32_t value = 0;
            for (std::size_t i = 0; i < 4; ++i)
                value |= static_cast<std::uint32_t>(static_cast<unsigned char>(data[at + i])) << (8 * i);
            return value;
        }

        std::uint32_t bigEndian32(const std::string& data, std::size_t at)
        {
            std::uint32_t value = 0;
            for (std::size_t i = 0; i < 4; ++i)
                value = (value << 8) | static_cast<unsigned char>(data[at + i]);
            return value;
        }

        // Seconds of a PCM wave file, from its header; negative if it isn't one
        float waveLength(const std::string& data)
        {
            if (data.size() < 12 || data.compare(0, 4, "RIFF") != 0 || data.compare(8, 4, "WAVE") != 0)
                return -1.f;
            std::uint32_t byteRate = 0;
            for (std::size_t at = 12; at + 8 <= data.size();)
            {
                const std::uint32_t size = littleEndian32(data, at + 4);
                if (data.compare(at, 4, "fmt ") == 0 && at + 20 <= data.size())
                    byteRate = littleEndian32(data, at + 16);
                else if (data.compare(at, 4, "data") == 0)
                    return byteRate == 0 ? -1.f : static_cast<float>(size) / static_cast<float>(byteRate);
                at += 8 + static_cast<std::size_t>(size) + (size & 1);
            }
            return -1.f;
        }

        // Seconds of an MPEG layer III file: its frame count (a Xing or Info header) or its constant bit rate
        float mp3Length(const std::string& data)
        {
            std::size_t at = 0;
            if (data.size() >= 10 && data.compare(0, 3, "ID3") == 0)
                at = 10
                    + ((static_cast<std::size_t>(data[6] & 0x7f) << 21) | (static_cast<std::size_t>(data[7] & 0x7f) << 14)
                        | (static_cast<std::size_t>(data[8] & 0x7f) << 7) | static_cast<std::size_t>(data[9] & 0x7f));
            for (; at + 4 <= data.size(); ++at)
            {
                const unsigned char b1 = static_cast<unsigned char>(data[at + 1]);
                if (static_cast<unsigned char>(data[at]) != 0xff || (b1 & 0xe0) != 0xe0)
                    continue;
                const int version = (b1 >> 3) & 3; // 3 MPEG-1, 2 MPEG-2, 0 MPEG-2.5
                const int layer = (b1 >> 1) & 3; // 1 layer III
                const unsigned char b2 = static_cast<unsigned char>(data[at + 2]);
                const int bitrateIndex = b2 >> 4;
                const int rateIndex = (b2 >> 2) & 3;
                if (version == 1 || layer != 1 || bitrateIndex == 0 || bitrateIndex == 15 || rateIndex == 3)
                    continue;
                static constexpr int sBitrates1[] = { 0, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320 };
                static constexpr int sBitrates2[] = { 0, 8, 16, 24, 32, 40, 48, 56, 64, 80, 96, 112, 128, 144, 160 };
                static constexpr int sRates[] = { 44100, 48000, 32000 };
                const bool mpeg1 = version == 3;
                const int bitrate = (mpeg1 ? sBitrates1 : sBitrates2)[bitrateIndex] * 1000;
                const int rate = sRates[rateIndex] / (mpeg1 ? 1 : (version == 2 ? 2 : 4));
                const int samplesPerFrame = mpeg1 ? 1152 : 576;
                const bool mono = (static_cast<unsigned char>(data[at + 3]) >> 6) == 3;
                const std::size_t xing = at + 4 + (mpeg1 ? (mono ? 17 : 32) : (mono ? 9 : 17));
                if (xing + 12 <= data.size()
                    && (data.compare(xing, 4, "Xing") == 0 || data.compare(xing, 4, "Info") == 0)
                    && (bigEndian32(data, xing + 4) & 1) != 0)
                    return static_cast<float>(bigEndian32(data, xing + 8)) * samplesPerFrame / rate;
                return static_cast<float>(data.size() - at) * 8.f / static_cast<float>(bitrate);
            }
            return -1.f;
        }
    }

    bool ServerSoundManager::reported(const MWWorld::ConstPtr& reference) const
    {
        if (reference.isEmpty() || !reference.isInCell())
            return false;
        // A landing outside the script phases; a player hears its own body land
        return mPresentation.isCapturing()
            || (MWMechanics::soundsPresented() && !MWBase::Environment::get().getWorld()->isRemotePlayer(reference));
    }

    bool ServerSoundManager::startLoop(const MWWorld::ConstPtr& reference, const ESM::RefId& soundId,
        std::string_view file, float volume, float pitch, MWSound::PlayMode mode)
    {
        if (!(static_cast<int>(mode) & static_cast<int>(MWSound::PlayMode::Loop)) || !reported(reference)
            || !reference.getCellRef().getRefNum().isSet()
            || MWBase::Environment::get().getWorld()->isRemotePlayer(reference))
            return false;
        Presentation::Loop loop;
        loop.mObject = reference.getCellRef().getRefNum();
        loop.mSound = soundId;
        loop.mFile = std::string(file);
        loop.mVolume = volume;
        loop.mPitch = pitch;
        loop.mMode = static_cast<int>(mode);
        mPresentation.startLoop(std::move(loop));
        return true;
    }

    bool ServerSoundManager::getSoundPlaying(const MWWorld::ConstPtr& reference, const ESM::RefId& soundId) const
    {
        if (!reference.isEmpty() && mPresentation.isLooping(reference.getCellRef().getRefNum(), soundId, {}))
            return true;
        return MWSound::SoundManager::getSoundPlaying(reference, soundId);
    }

    bool ServerSoundManager::getSoundPlaying(
        const MWWorld::ConstPtr& reference, VFS::Path::NormalizedView fileName) const
    {
        if (!reference.isEmpty()
            && mPresentation.isLooping(reference.getCellRef().getRefNum(), ESM::RefId(), fileName.value()))
            return true;
        return MWSound::SoundManager::getSoundPlaying(reference, fileName);
    }

    void ServerSoundManager::stopSound3D(const MWWorld::ConstPtr& reference, const ESM::RefId& soundId)
    {
        if (!reference.isEmpty() && !soundId.empty())
            mPresentation.stopLoops(reference.getCellRef().getRefNum(), soundId, {});
        MWSound::SoundManager::stopSound3D(reference, soundId);
    }

    void ServerSoundManager::stopSound3D(const MWWorld::ConstPtr& reference, VFS::Path::NormalizedView fileName)
    {
        if (!reference.isEmpty() && !fileName.value().empty())
            mPresentation.stopLoops(reference.getCellRef().getRefNum(), ESM::RefId(), fileName.value());
        MWSound::SoundManager::stopSound3D(reference, fileName);
    }

    void ServerSoundManager::stopSound3D(const MWWorld::ConstPtr& reference)
    {
        if (!reference.isEmpty())
            mPresentation.stopLoops(reference.getCellRef().getRefNum(), ESM::RefId(), {});
        MWSound::SoundManager::stopSound3D(reference);
    }

    void ServerSoundManager::fadeOutSound3D(
        const MWWorld::ConstPtr& reference, const ESM::RefId& soundId, float duration)
    {
        if (!reference.isEmpty() && !soundId.empty())
            mPresentation.stopLoops(reference.getCellRef().getRefNum(), soundId, {});
        MWSound::SoundManager::fadeOutSound3D(reference, soundId, duration);
    }

    void ServerSoundManager::addAttached(const MWWorld::ConstPtr& reference, Presentation::Sound sound)
    {
        if (!reported(reference))
            return;
        // By RefNum so clients find their own copy; objects without one play at their position
        if (reference.getCellRef().getRefNum().isSet())
            sound.mObject = reference.getCellRef().getRefNum();
        sound.mPosition = reference.getRefData().getPosition().asVec3();
        sound.mWorldspace = reference.getCell()->getCell()->getWorldSpace();
        mPresentation.add(std::move(sound));
    }

    void ServerSoundManager::addSay(
        const MWWorld::ConstPtr& reference, std::string_view file, std::string_view subtitle)
    {
        if (mUnsaid.contains(file))
            return;
        // How long the line lasts, from its voice file (stock plays the .mp3 for a .wav that isn't there)
        auto known = mVoiceLengths.find(file);
        if (known == mVoiceLengths.end())
        {
            float length = -1.f;
            const VFS::Path::Normalized path
                = Misc::ResourceHelpers::correctSoundPath(VFS::Path::Normalized(file), *mVFS);
            if (mVFS->exists(path))
            {
                const Files::IStreamPtr stream = mVFS->get(path);
                const std::string data((std::istreambuf_iterator<char>(*stream)), std::istreambuf_iterator<char>());
                length = waveLength(data);
                if (length < 0)
                    length = mp3Length(data);
            }
            if (length < 0)
                length = 1.f + 0.06f * static_cast<float>(subtitle.size()); // about as long as its subtitle reads
            known = mVoiceLengths.emplace(std::string(file), length).first;
        }
        Log(Debug::Info) << "Voice: " << reference.getCellRef().getRefId() << " says " << file << " (" << known->second
                         << " s)";
        const auto now = std::chrono::steady_clock::now();
        std::erase_if(mSaying, [&](const auto& entry) { return entry.second <= now; });
        mSaying[reference.mRef] = now + std::chrono::milliseconds(static_cast<int>(known->second * 1000.f));

        Presentation::Sound sound;
        sound.mFile = std::string(file);
        sound.mVoice = true;
        sound.mSubtitle = std::string(subtitle);
        addAttached(reference, std::move(sound));
    }

    void ServerSoundManager::skipNameQuestions(const MWWorld::ESMStore& store)
    {
        static const std::regex sSay(R"re(\bsay\s*,?\s*"([^"]+)")re");
        for (const ESM::Script& script : store.get<ESM::Script>())
        {
            const std::string text = Misc::StringUtils::lowerCase(script.mScriptText);
            for (std::size_t menu = text.find("enablenamemenu"); menu != std::string::npos;
                 menu = text.find("enablenamemenu", menu + 1))
            {
                // The last line said before it, outside comments
                std::string file;
                const std::string before = text.substr(0, menu);
                for (auto it = std::sregex_iterator(before.begin(), before.end(), sSay); it != std::sregex_iterator();
                     ++it)
                {
                    const std::size_t lineStart = before.rfind('\n', static_cast<std::size_t>(it->position())) + 1;
                    if (before.find(';', lineStart) > static_cast<std::size_t>(it->position()))
                        file = (*it)[1].str();
                }
                if (file.empty())
                    continue;
                const std::string path
                    = Misc::ResourceHelpers::correctSoundPath(VFS::Path::Normalized(file)).value();
                if (mUnsaid.insert(path).second)
                    Log(Debug::Info) << "Voice: " << path << " asks the name (" << script.mId
                                     << "); not said, the login gave it";
            }
        }
    }

    bool ServerSoundManager::sayActive(const MWWorld::ConstPtr& reference) const
    {
        return !sayDone(reference);
    }

    bool ServerSoundManager::sayDone(const MWWorld::ConstPtr& reference) const
    {
        const auto found = mSaying.find(reference.mRef);
        return found == mSaying.end() || found->second <= std::chrono::steady_clock::now();
    }

    void ServerSoundManager::stopSay(const MWWorld::ConstPtr& reference)
    {
        mSaying.erase(reference.mRef);
    }

    MWSound::Sound* ServerSoundManager::playSound3D(const MWWorld::ConstPtr& reference, const ESM::RefId& soundId,
        float volume, float pitch, MWSound::Type type, MWSound::PlayMode mode, float offset)
    {
        if (!startLoop(reference, soundId, {}, volume, pitch, mode))
        {
            Presentation::Sound sound;
            sound.mSound = soundId;
            sound.mVolume = volume;
            sound.mPitch = pitch;
            addAttached(reference, std::move(sound));
        }
        return MWSound::SoundManager::playSound3D(reference, soundId, volume, pitch, type, mode, offset);
    }

    MWSound::Sound* ServerSoundManager::playSound3D(const MWWorld::ConstPtr& reference,
        VFS::Path::NormalizedView fileName, float volume, float pitch, MWSound::Type type, MWSound::PlayMode mode,
        float offset)
    {
        if (!startLoop(reference, ESM::RefId(), fileName.value(), volume, pitch, mode))
        {
            Presentation::Sound sound;
            sound.mFile = std::string(fileName.value());
            sound.mVolume = volume;
            sound.mPitch = pitch;
            addAttached(reference, std::move(sound));
        }
        return MWSound::SoundManager::playSound3D(reference, fileName, volume, pitch, type, mode, offset);
    }

    MWSound::Sound* ServerSoundManager::playSound3D(const osg::Vec3f& initialPos, const ESM::RefId& soundId,
        float volume, float pitch, MWSound::Type type, MWSound::PlayMode mode, float offset)
    {
        Presentation::Sound sound;
        sound.mSound = soundId;
        sound.mPosition = initialPos;
        sound.mVolume = volume;
        sound.mPitch = pitch;
        mPresentation.add(std::move(sound));
        return MWSound::SoundManager::playSound3D(initialPos, soundId, volume, pitch, type, mode, offset);
    }
}
