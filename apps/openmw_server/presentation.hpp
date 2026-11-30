#ifndef OPENMW_SERVER_PRESENTATION_H
#define OPENMW_SERVER_PRESENTATION_H

#include <chrono>
#include <map>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include <osg/Vec3f>

#include <components/esm/refid.hpp>
#include <components/esm3/cellref.hpp>

#include "../openmw/mwsound/soundmanagerimp.hpp"

namespace MWWorld
{
    class ESMStore;
}

namespace OMWServer
{
    /// Sounds and effects started by server scripts, kept so nearby players can be told.
    /// Animation-driven ones each client plays itself.
    class Presentation
    {
    public:
        struct Sound
        {
            std::optional<ESM::RefNum> mObject; // attached to this object, else at mPosition
            osg::Vec3f mPosition;
            ESM::RefId mWorldspace; // empty if unknown
            ESM::RefId mSound; // a sound record, or
            std::string mFile; // a sound file
            float mVolume = 1;
            float mPitch = 1;
            bool mVoice = false; // a script's Say
            std::string mSubtitle;
        };

        /// Added to or removed from an object's animation
        struct ObjectEffect
        {
            ESM::RefNum mObject;
            osg::Vec3f mPosition;
            ESM::RefId mWorldspace;
            bool mRemove = false;
            std::string mModel;
            std::string mEffectId; // removing: empty for all
            std::string mBone;
            std::string mTexture;
            bool mLoop = false;
            bool mAmbientLight = true;
        };

        /// A sound looping on an object until stopped: state, told to those who see the object
        struct Loop
        {
            ESM::RefNum mObject;
            ESM::RefId mSound; // a sound record, or
            std::string mFile; // a sound file
            float mVolume = 1;
            float mPitch = 1;
            int mMode = 0;
        };

        struct Effect
        {
            std::string mModel;
            std::string mTexture;
            osg::Vec3f mPosition;
            float mScale = 1;
            bool mMagic = false;
            bool mAmbientLight = true;
        };

        /// Sounds and effects are only kept during a tick's script phases
        void setCapturing(bool capturing);
        bool isCapturing() const;

        class Capture
        {
        public:
            explicit Capture(Presentation& presentation)
                : mPresentation(presentation)
            {
                mPresentation.setCapturing(true);
            }
            ~Capture() { mPresentation.setCapturing(false); }
            Capture(const Capture&) = delete;
            Capture& operator=(const Capture&) = delete;

        private:
            Presentation& mPresentation;
        };

        void add(Sound sound);
        void add(Effect effect);
        /// Kept outside script phases too, so players always see a loop end
        void add(ObjectEffect effect);

        void take(std::vector<Sound>& sounds, std::vector<Effect>& effects, std::vector<ObjectEffect>& objectEffects);

        void startLoop(Loop loop);
        /// An empty sound and file stop all of the object's
        void stopLoops(const ESM::RefNum& object, const ESM::RefId& sound, std::string_view file);
        bool isLooping(const ESM::RefNum& object, const ESM::RefId& sound, std::string_view file) const;
        std::vector<Loop> loops() const;

    private:
        mutable std::mutex mMutex; // Lua may run on its worker thread
        bool mCapturing = false;
        std::vector<Sound> mSounds;
        std::vector<Effect> mEffects;
        std::vector<ObjectEffect> mObjectEffects;
        std::vector<Loop> mLoops;
    };

    /// The engine's sound manager, silent here, reporting 3D sounds to the presentation
    class ServerSoundManager : public MWSound::SoundManager
    {
    public:
        ServerSoundManager(const VFS::Manager* vfs, Presentation& presentation);

        MWSound::Sound* playSound3D(const MWWorld::ConstPtr& reference, const ESM::RefId& soundId, float volume,
            float pitch, MWSound::Type type, MWSound::PlayMode mode, float offset) override;
        MWSound::Sound* playSound3D(const MWWorld::ConstPtr& reference, VFS::Path::NormalizedView fileName,
            float volume, float pitch, MWSound::Type type, MWSound::PlayMode mode, float offset) override;
        MWSound::Sound* playSound3D(const osg::Vec3f& initialPos, const ESM::RefId& soundId, float volume, float pitch,
            MWSound::Type type, MWSound::PlayMode mode, float offset) override;

        /// Loops are kept, so a script waiting for one to end sees it play, as with a sound device
        bool getSoundPlaying(const MWWorld::ConstPtr& reference, const ESM::RefId& soundId) const override;
        bool getSoundPlaying(const MWWorld::ConstPtr& reference, VFS::Path::NormalizedView fileName) const override;
        void stopSound3D(const MWWorld::ConstPtr& reference, const ESM::RefId& soundId) override;
        void stopSound3D(const MWWorld::ConstPtr& reference, VFS::Path::NormalizedView fileName) override;
        void stopSound3D(const MWWorld::ConstPtr& reference) override;
        void fadeOutSound3D(const MWWorld::ConstPtr& reference, const ESM::RefId& soundId, float duration) override;

        /// For the Say hook: reported, not played
        void addSay(const MWWorld::ConstPtr& reference, std::string_view file, std::string_view subtitle);

        /// The lines said just before a script opens the name menu: they ask the name, which the login gave, so
        /// they aren't said
        void skipNameQuestions(const MWWorld::ESMStore& store);

        /// A line is said for as long as its voice file lasts, as SayDone waits for it to end
        bool sayActive(const MWWorld::ConstPtr& reference = MWWorld::ConstPtr()) const override;
        bool sayDone(const MWWorld::ConstPtr& reference = MWWorld::ConstPtr()) const override;
        void stopSay(const MWWorld::ConstPtr& reference = MWWorld::ConstPtr()) override;

    private:
        bool reported(const MWWorld::ConstPtr& reference) const;
        void addAttached(const MWWorld::ConstPtr& reference, Presentation::Sound sound);
        /// False if this isn't a loop the presentation keeps
        bool startLoop(const MWWorld::ConstPtr& reference, const ESM::RefId& soundId, std::string_view file,
            float volume, float pitch, MWSound::PlayMode mode);

        Presentation& mPresentation;
        const VFS::Manager* mVFS;
        std::map<const MWWorld::LiveCellRefBase*, std::chrono::steady_clock::time_point> mSaying; // until
        std::map<std::string, float, std::less<>> mVoiceLengths; // seconds, by file
        std::set<std::string, std::less<>> mUnsaid; // voice files
    };
}

#endif
