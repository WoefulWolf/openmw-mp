#include "presentation.hpp"

#include <components/esm3/loadcell.hpp>

#include "../openmw/mwbase/environment.hpp"
#include "../openmw/mwbase/world.hpp"
#include "../openmw/mwmechanics/actorutil.hpp"
#include "../openmw/mwworld/cellstore.hpp"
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

    ServerSoundManager::ServerSoundManager(const VFS::Manager* vfs, Presentation& presentation)
        : MWSound::SoundManager(vfs, false)
        , mPresentation(presentation)
    {
    }

    void ServerSoundManager::addAttached(const MWWorld::ConstPtr& reference, Presentation::Sound sound)
    {
        if (reference.isEmpty() || !reference.isInCell())
            return;
        // A landing outside the script phases; a player hears its own body land
        if (!mPresentation.isCapturing()
            && (!MWMechanics::soundsPresented() || MWBase::Environment::get().getWorld()->isRemotePlayer(reference)))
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
        Presentation::Sound sound;
        sound.mFile = std::string(file);
        sound.mVoice = true;
        sound.mSubtitle = std::string(subtitle);
        addAttached(reference, std::move(sound));
    }

    MWSound::Sound* ServerSoundManager::playSound3D(const MWWorld::ConstPtr& reference, const ESM::RefId& soundId,
        float volume, float pitch, MWSound::Type type, MWSound::PlayMode mode, float offset)
    {
        Presentation::Sound sound;
        sound.mSound = soundId;
        sound.mVolume = volume;
        sound.mPitch = pitch;
        addAttached(reference, std::move(sound));
        return MWSound::SoundManager::playSound3D(reference, soundId, volume, pitch, type, mode, offset);
    }

    MWSound::Sound* ServerSoundManager::playSound3D(const MWWorld::ConstPtr& reference,
        VFS::Path::NormalizedView fileName, float volume, float pitch, MWSound::Type type, MWSound::PlayMode mode,
        float offset)
    {
        Presentation::Sound sound;
        sound.mFile = std::string(fileName.value());
        sound.mVolume = volume;
        sound.mPitch = pitch;
        addAttached(reference, std::move(sound));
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
