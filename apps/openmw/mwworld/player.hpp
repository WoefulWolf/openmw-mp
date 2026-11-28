#ifndef GAME_MWWORLD_PLAYER_H
#define GAME_MWWORLD_PLAYER_H

#include <functional>
#include <map>
#include <set>

#include "../mwworld/livecellref.hpp"

#include "../mwmechanics/drawstate.hpp"

#include <components/esm/attr.hpp>
#include <components/esm/refid.hpp>
#include <components/esm3/refnum.hpp>
#include <components/esm3/loadnpc.hpp>
#include <components/esm3/loadskil.hpp>

namespace ESM
{
    class ESMWriter;
    class ESMReader;
}

namespace Loading
{
    class Listener;
}

namespace MWWorld
{
    class CellStore;
    class ConstPtr;

    /// \brief NPC object representing the player and additional player data
    class Player
    {
        LiveCellRef<ESM::NPC> mPlayer;
        MWWorld::CellStore* mCellStore;
        ESM::RefId mSign;

        osg::Vec3f mLastKnownExteriorPosition;

        ESM::Position mMarkedPosition;
        // If no position was marked, this is nullptr
        CellStore* mMarkedCell;

        bool mTeleported;

        int mCurrentCrimeId; // the id assigned witnesses
        int mPaidCrimeId; // the last id paid off (0 bounty)
        std::map<int, ESM::RefNum> mCrimeOffenders; // remote players' crimes by id
        std::set<int> mPaidCrimes; // remote players' crimes paid off

        typedef std::map<ESM::RefId, ESM::RefId> PreviousItems; // previous equipped items, needed for bound spells
        PreviousItems mPreviousItems;

        // Saved stats prior to becoming a werewolf
        std::map<ESM::RefId, float> mSaveSkills;
        std::map<ESM::RefId, float> mSaveAttributes;

        bool mJumping;

        std::function<bool(const MWWorld::Ptr&)> mActivationInterceptor;
        std::function<bool(const MWWorld::Ptr&)> mUseInterceptor;
        std::function<bool(const MWWorld::Ptr&)> mTakeInterceptor;
        std::function<void(const MWWorld::Ptr&)> mDropListener;
        std::function<bool()> mDeathInterceptor;

    public:
        Player(const ESM::NPC* player);

        void saveStats();
        void restoreStats();
        void setWerewolfStats();

        // For mark/recall magic effects
        void markPosition(CellStore* markedCell, const ESM::Position& markedPosition);
        void getMarkedPosition(CellStore*& markedCell, ESM::Position& markedPosition) const;

        /// Interiors can not always be mapped to a world position. However
        /// world position is still required for divine / almsivi magic effects
        /// and the player arrow on the global map.
        void setLastKnownExteriorPosition(const osg::Vec3f& position) { mLastKnownExteriorPosition = position; }
        osg::Vec3f getLastKnownExteriorPosition() const { return mLastKnownExteriorPosition; }

        void set(const ESM::NPC* player);

        void setCell(MWWorld::CellStore* cellStore);

        MWWorld::Ptr getPlayer();
        MWWorld::ConstPtr getConstPlayer() const;

        void setBirthSign(const ESM::RefId& sign);
        const ESM::RefId& getBirthSign() const;

        void setDrawState(MWMechanics::DrawState state);
        MWMechanics::DrawState getDrawState(); /// \todo constness

        /// Activate the object under the crosshair, if any
        void activate();

        /// Multiplayer: returning true means the server handles the activation
        using ActivationInterceptor = std::function<bool(const MWWorld::Ptr& object)>;
        void setActivationInterceptor(ActivationInterceptor interceptor) { mActivationInterceptor = std::move(interceptor); }
        bool interceptActivation(const MWWorld::Ptr& object) const
        {
            return mActivationInterceptor && mActivationInterceptor(object);
        }

        /// Multiplayer: true takes over an item use; drops into the world are reported
        void setUseInterceptor(std::function<bool(const MWWorld::Ptr& item)> interceptor)
        {
            mUseInterceptor = std::move(interceptor);
        }
        bool interceptUse(const MWWorld::Ptr& item) const { return mUseInterceptor && mUseInterceptor(item); }
        /// Multiplayer: true takes over taking an object (a book's Take button)
        void setTakeInterceptor(std::function<bool(const MWWorld::Ptr& object)> interceptor)
        {
            mTakeInterceptor = std::move(interceptor);
        }
        bool interceptTake(const MWWorld::Ptr& object) const { return mTakeInterceptor && mTakeInterceptor(object); }
        /// Multiplayer: true takes over the end of death instead of the load game offer
        void setDeathInterceptor(std::function<bool()> interceptor) { mDeathInterceptor = std::move(interceptor); }
        bool interceptDeath() const { return mDeathInterceptor && mDeathInterceptor(); }

        void setDropListener(std::function<void(const MWWorld::Ptr& dropped)> listener)
        {
            mDropListener = std::move(listener);
        }
        void notifyDropped(const MWWorld::Ptr& dropped) const
        {
            if (mDropListener)
                mDropListener(dropped);
        }

        void yaw(float yaw);
        void pitch(float pitch);
        void roll(float roll);

        bool wasTeleported() const;
        void setTeleported(bool teleported);

        void setJumping(bool jumping);
        bool getJumping() const;

        /// Checks all nearby actors to see if anyone has an aipackage against you
        bool isInCombat();

        bool enemiesNearby();

        void clear();

        void write(ESM::ESMWriter& writer, Loading::Listener& progress) const;

        bool readRecord(ESM::ESMReader& reader, uint32_t type);

        int getNewCrimeId(); // get new id for witnesses
        void recordCrimeId(); // record the paid crime id when bounty is 0
        int getCrimeId() const; // get the last paid crime id

        /// Multiplayer: tracks remote offenders by crime id, so each pays off only their own
        int getNewCrimeId(const MWWorld::Ptr& offender);
        void recordCrimeId(const MWWorld::Ptr& offender);
        bool isCrimePaid(int id) const;
        /// Unpaid remote crimes by id, and paid ones kept for witnesses yet to calm
        std::map<int, ESM::RefNum>& crimeOffenders() { return mCrimeOffenders; }
        std::set<int>& paidCrimes() { return mPaidCrimes; }
        int getLastCrimeId() const { return mCurrentCrimeId; }
        void setLastCrimeId(int id) { mCurrentCrimeId = id; }

        void setPreviousItem(const ESM::RefId& boundItemId, const ESM::RefId& previousItemId);
        ESM::RefId getPreviousItem(const ESM::RefId& boundItemId);
        void erasePreviousItem(const ESM::RefId& boundItemId);

        void setSelectedSpell(const ESM::RefId& spellId);

        void update();
    };
}
#endif
