#include "messages.hpp"

#include <algorithm>
#include <cmath>

#include "codec.hpp"

namespace Multiplayer::Protocol
{
    namespace
    {
        enum class Type : std::uint8_t
        {
            Hello = 1,
            Input = 2,
            Activate = 3,
            UseItem = 4,
            Unequip = 5,
            Drop = 6,
            ContainerMove = 7,
            ContainerClose = 8,
            SelectMagic = 9,
            Talk = 10,
            DialogueAction = 11,
            TestConsole = 12,
            ChoiceAnswer = 13,
            UseTool = 14,
            Rest = 15,
            LevelUp = 16,
            ClientMapPiece = 17,
            Trade = 18,
            ServiceUse = 19,
            ChargenChoice = 20,
            Welcome = 101,
            Reject = 102,
            PlayerJoined = 103,
            PlayerLeft = 104,
            Snapshot = 105,
            InventoryState = 106,
            ObjectsRemoved = 107,
            ObjectPlaced = 108,
            ContainerContents = 109,
            CharacterStats = 110,
            PlayerEquipment = 111,
            WorldSound = 112,
            WorldEffect = 113,
            ActorEffect = 114,
            PlayerActiveSpells = 115,
            ActorEquipment = 116,
            AccountInfo = 117,
            DialogueReply = 118,
            Notice = 119,
            JournalState = 120,
            PhaseState = 121,
            LockStates = 122,
            ObjectsRestored = 123,
            ResetTimes = 124,
            JailSentence = 125,
            Choice = 126,
            ObjectMoves = 127,
            RestMenu = 128,
            LevelUpReady = 129,
            SkillRaised = 130,
            CastOutcome = 131,
            ServerMapPiece = 132,
            Rested = 133,
            ServiceOpen = 134,
            TradeResult = 135,
            ServiceDone = 136,
            Records = 137,
            PickpocketState = 138,
            WorldClock = 139,
            PlayerAppearance = 140,
            ChargenMenu = 141,
            ControlState = 142,
        };

        void writeItemState(Writer& w, const InventoryItem& item)
        {
            w.write(item.mCharge);
            w.write(item.mEnchantCharge);
            w.writeString(item.mSoul);
        }

        void readItemState(Reader& r, InventoryItem& item)
        {
            item.mCharge = r.read<std::int32_t>();
            item.mEnchantCharge = r.read<float>();
            item.mSoul = r.readString(maxRecordIdLength);
            if (!std::isfinite(item.mEnchantCharge))
                throw DecodeError("item charge out of range");
        }

        void writeVec3(Writer& w, const Vec3& v)
        {
            w.write(v.mX);
            w.write(v.mY);
            w.write(v.mZ);
        }

        Vec3 readVec3(Reader& r)
        {
            Vec3 v;
            v.mX = r.read<float>();
            v.mY = r.read<float>();
            v.mZ = r.read<float>();
            return v;
        }

        void writeRefNum(Writer& w, const RefNum& refNum)
        {
            w.write(refNum.mIndex);
            w.write(refNum.mContentFile);
        }

        RefNum readRefNum(Reader& r)
        {
            RefNum refNum;
            refNum.mIndex = r.read<std::uint32_t>();
            refNum.mContentFile = r.read<std::int32_t>();
            return refNum;
        }

        void writeMapPiece(Writer& w, Type type, const MapPiece& m)
        {
            if (m.mData.size() > maxMapPiece || m.mTotal > maxMapBytes || m.mOffset + m.mData.size() > m.mTotal)
                throw std::length_error("map piece out of range for the wire format");
            w.write(static_cast<std::uint8_t>(type));
            w.write(m.mTotal);
            w.write(m.mOffset);
            w.writeBlob(m.mData);
        }

        MapPiece readMapPiece(Reader& r)
        {
            MapPiece m;
            m.mTotal = r.read<std::uint32_t>();
            m.mOffset = r.read<std::uint32_t>();
            m.mData = r.readBlob(maxMapPiece);
            if (m.mTotal > maxMapBytes || m.mOffset > m.mTotal || m.mData.size() > m.mTotal - m.mOffset)
                throw DecodeError("map piece out of range");
            return m;
        }

        float readUnit(Reader& r)
        {
            return std::clamp(r.read<float>(), -1.f, 1.f);
        }

        struct ClientEncoder
        {
            Writer& w;

            void operator()(const Hello& m) const
            {
                w.write(static_cast<std::uint8_t>(Type::Hello));
                w.write(m.mVersion);
                w.writeString(m.mName);
                w.write(static_cast<std::uint16_t>(m.mContentFiles.size()));
                for (const std::string& file : m.mContentFiles)
                    w.writeString(file);
                w.writeString(m.mAccount);
                w.writeString(m.mPassword);
                w.writeString(m.mDeleteCharacter);
            }

            void operator()(const Input& m) const
            {
                w.write(static_cast<std::uint8_t>(Type::Input));
                w.write(m.mSequence);
                w.write(m.mYaw);
                w.write(m.mPitch);
                w.write(m.mForward);
                w.write(m.mRight);
                w.write(m.mFlags);
                w.write(m.mJumps);
                w.write(m.mTeleports);
                w.write(m.mStance);
                w.write(m.mAttacks);
                writeVec3(w, m.mPosition);
            }

            void operator()(const Activate& m) const
            {
                w.write(static_cast<std::uint8_t>(Type::Activate));
                w.write(m.mTarget.mIndex);
                w.write(m.mTarget.mContentFile);
                w.write(m.mTake);
            }

            void operator()(const TestConsole& m) const
            {
                w.write(static_cast<std::uint8_t>(Type::TestConsole));
                w.writeString(m.mLine);
            }

            void operator()(const ChoiceAnswer& m) const
            {
                w.write(static_cast<std::uint8_t>(Type::ChoiceAnswer));
                w.write(m.mButton);
            }

            void operator()(const UseTool& m) const
            {
                w.write(static_cast<std::uint8_t>(Type::UseTool));
                writeRefNum(w, m.mTarget);
            }

            void operator()(const Rest& m) const
            {
                w.write(static_cast<std::uint8_t>(Type::Rest));
                w.write(m.mHours);
                w.write(m.mSleep);
            }

            void operator()(const MapPiece& m) const { writeMapPiece(w, Type::ClientMapPiece, m); }

            void operator()(const Trade& m) const
            {
                w.write(static_cast<std::uint8_t>(Type::Trade));
                writeRefNum(w, m.mMerchant);
                w.write(m.mBalance);
                for (const std::vector<InventoryItem>* items : { &m.mBought, &m.mSold })
                {
                    w.write(static_cast<std::uint16_t>(items->size()));
                    for (const InventoryItem& item : *items)
                    {
                        w.writeString(item.mRecord);
                        w.write(item.mCount);
                        writeItemState(w, item);
                    }
                }
            }

            void operator()(const ChargenChoice& m) const
            {
                w.write(static_cast<std::uint8_t>(Type::ChargenChoice));
                w.write(m.mKind);
                w.writeString(m.mRace);
                w.writeString(m.mHead);
                w.writeString(m.mHair);
                w.write(m.mFemale);
                w.writeString(m.mId);
                w.writeString(m.mName);
                w.writeString(m.mDescription);
                w.write(m.mSpecialization);
                for (const std::vector<std::string>* list : { &m.mAttributes, &m.mMajorSkills, &m.mMinorSkills })
                {
                    w.write(static_cast<std::uint16_t>(list->size()));
                    for (const std::string& id : *list)
                        w.writeString(id);
                }
            }

            void operator()(const ServiceUse& m) const
            {
                w.write(static_cast<std::uint8_t>(Type::ServiceUse));
                writeRefNum(w, m.mActor);
                w.write(m.mService);
                w.writeString(m.mId);
                w.writeString(m.mItem.mRecord);
                w.write(m.mItem.mCount);
                writeItemState(w, m.mItem);
                w.writeString(m.mName);
                w.write(static_cast<std::uint16_t>(m.mEffects.size()));
                for (const MagicEffect& effect : m.mEffects)
                {
                    w.writeString(effect.mEffect);
                    w.writeString(effect.mSkill);
                    w.writeString(effect.mAttribute);
                    w.write(effect.mRange);
                    w.write(effect.mArea);
                    w.write(effect.mDuration);
                    w.write(effect.mMagnitudeMin);
                    w.write(effect.mMagnitudeMax);
                }
                w.writeString(m.mGem.mRecord);
                w.write(m.mGem.mCount);
                writeItemState(w, m.mGem);
                w.write(m.mCastStyle);
                w.write(static_cast<std::uint16_t>(m.mIngredients.size()));
                for (const InventoryItem& item : m.mIngredients)
                {
                    w.writeString(item.mRecord);
                    w.write(item.mCount);
                    writeItemState(w, item);
                }
                w.write(m.mCount);
            }

            void operator()(const LevelUp& m) const
            {
                w.write(static_cast<std::uint8_t>(Type::LevelUp));
                w.write(static_cast<std::uint8_t>(m.mAttributes.size()));
                for (const std::string& attribute : m.mAttributes)
                    w.writeString(attribute);
            }

            void operator()(const Talk& m) const
            {
                w.write(static_cast<std::uint8_t>(Type::Talk));
                writeRefNum(w, m.mActor);
            }

            void operator()(const DialogueAction& m) const
            {
                w.write(static_cast<std::uint8_t>(Type::DialogueAction));
                w.write(m.mKind);
                w.writeString(m.mTopic);
                w.write(m.mChoice);
            }

            void operator()(const UseItem& m) const
            {
                w.write(static_cast<std::uint8_t>(Type::UseItem));
                w.writeString(m.mRecord);
            }

            void operator()(const Unequip& m) const
            {
                w.write(static_cast<std::uint8_t>(Type::Unequip));
                w.write(m.mSlot);
            }

            void operator()(const ContainerMove& m) const
            {
                w.write(static_cast<std::uint8_t>(Type::ContainerMove));
                writeRefNum(w, m.mContainer);
                w.writeString(m.mRecord);
                w.write(m.mCount);
                w.write(m.mTake);
            }

            void operator()(const SelectMagic& m) const
            {
                w.write(static_cast<std::uint8_t>(Type::SelectMagic));
                w.writeString(m.mSpell);
                w.writeString(m.mItem);
            }

            void operator()(const ContainerClose& m) const
            {
                w.write(static_cast<std::uint8_t>(Type::ContainerClose));
                writeRefNum(w, m.mContainer);
            }

            void operator()(const Drop& m) const
            {
                w.write(static_cast<std::uint8_t>(Type::Drop));
                w.writeString(m.mRecord);
                w.write(m.mCount);
                writeVec3(w, m.mPosition);
                w.write(m.mYaw);
                writeRefNum(w, m.mLocalObject);
                w.write(m.mCharge);
                w.write(m.mEnchantCharge);
                w.writeString(m.mSoul);
            }
        };

        struct ServerEncoder
        {
            Writer& w;

            void operator()(const Welcome& m) const
            {
                w.write(static_cast<std::uint8_t>(Type::Welcome));
                w.write(m.mPlayerId);
                w.write(m.mTickRate);
                writeVec3(w, m.mPosition);
                w.write(m.mYaw);
                w.writeString(m.mCell);
            }

            void operator()(const Reject& m) const
            {
                w.write(static_cast<std::uint8_t>(Type::Reject));
                w.writeString(m.mReason);
            }

            void operator()(const DialogueReply& m) const
            {
                w.write(static_cast<std::uint8_t>(Type::DialogueReply));
                writeRefNum(w, m.mActor);
                w.write(m.mStatus);
                w.write(static_cast<std::uint8_t>(m.mResponses.size()));
                for (const DialogueReply::Response& response : m.mResponses)
                {
                    w.writeString(response.mTitle);
                    w.writeString(response.mText);
                }
                w.write(static_cast<std::uint16_t>(m.mTopics.size()));
                for (const DialogueReply::Topic& topic : m.mTopics)
                {
                    w.writeString(topic.mName);
                    w.write(topic.mFlags);
                }
                w.write(static_cast<std::uint8_t>(m.mChoices.size()));
                for (const auto& [text, id] : m.mChoices)
                {
                    w.writeString(text);
                    w.write(id);
                }
                w.write(m.mGoodbye);
                w.write(m.mDisposition);
                w.write(m.mCrimeDisposition);
                w.write(m.mGold);
            }

            void operator()(const Notice& m) const
            {
                w.write(static_cast<std::uint8_t>(Type::Notice));
                w.writeString(m.mText);
            }

            void operator()(const ObjectMoves& m) const
            {
                w.write(static_cast<std::uint8_t>(Type::ObjectMoves));
                w.write(static_cast<std::uint16_t>(m.mObjects.size()));
                for (const ObjectMove& object : m.mObjects)
                {
                    writeRefNum(w, object.mRefNum);
                    writeVec3(w, object.mPosition);
                    writeVec3(w, object.mRotation);
                    for (const float value : object.mAttitude)
                        w.write(value);
                }
            }

            void operator()(const RestMenu& m) const
            {
                w.write(static_cast<std::uint8_t>(Type::RestMenu));
                writeRefNum(w, m.mBed);
            }

            void operator()(const LevelUpReady&) const { w.write(static_cast<std::uint8_t>(Type::LevelUpReady)); }

            void operator()(const MapPiece& m) const { writeMapPiece(w, Type::ServerMapPiece, m); }

            void operator()(const ServiceOpen& m) const
            {
                w.write(static_cast<std::uint8_t>(Type::ServiceOpen));
                writeRefNum(w, m.mActor);
                w.write(m.mService);
                w.write(static_cast<std::uint16_t>(m.mGoods.size()));
                for (const InventoryItem& item : m.mGoods)
                {
                    w.writeString(item.mRecord);
                    w.write(item.mCount);
                    writeItemState(w, item);
                }
                w.write(m.mGold);
            }

            void operator()(const ServiceDone& m) const
            {
                w.write(static_cast<std::uint8_t>(Type::ServiceDone));
                writeRefNum(w, m.mActor);
                w.write(m.mService);
                w.write(m.mDone);
                w.writeString(m.mId);
            }

            void operator()(const WorldClock& m) const
            {
                w.write(static_cast<std::uint8_t>(Type::WorldClock));
                w.write(m.mYear);
                w.write(m.mMonth);
                w.write(m.mDay);
                w.write(m.mDaysPassed);
                w.write(m.mHour);
                w.write(m.mTimeScale);
                w.write(static_cast<std::uint16_t>(m.mWeather.size()));
                for (const WorldClock::RegionWeather& weather : m.mWeather)
                {
                    w.writeString(weather.mRegion);
                    w.writeString(weather.mWeather);
                }
            }

            void operator()(const PickpocketState& m) const
            {
                w.write(static_cast<std::uint8_t>(Type::PickpocketState));
                writeRefNum(w, m.mActor);
                w.write(m.mOpen);
                w.write(static_cast<std::uint16_t>(m.mItems.size()));
                for (const InventoryItem& item : m.mItems)
                {
                    w.writeString(item.mRecord);
                    w.write(item.mCount);
                    writeItemState(w, item);
                }
            }

            void operator()(const Records& m) const
            {
                w.write(static_cast<std::uint8_t>(Type::Records));
                w.write(static_cast<std::uint16_t>(m.mRecords.size()));
                for (const std::vector<std::byte>& record : m.mRecords)
                    w.writeBlob(record);
            }

            void operator()(const TradeResult& m) const
            {
                w.write(static_cast<std::uint8_t>(Type::TradeResult));
                writeRefNum(w, m.mMerchant);
                w.write(m.mAccepted);
                w.write(m.mGold);
            }

            void operator()(const Rested& m) const
            {
                w.write(static_cast<std::uint8_t>(Type::Rested));
                w.write(m.mHours);
                w.write(m.mLevelUp);
            }

            void operator()(const CastOutcome& m) const
            {
                w.write(static_cast<std::uint8_t>(Type::CastOutcome));
                w.write(m.mAttach);
                writeRefNum(w, m.mObject);
                w.write(m.mPlayerId);
                w.write(m.mSucceeded);
            }

            void operator()(const SkillRaised& m) const
            {
                w.write(static_cast<std::uint8_t>(Type::SkillRaised));
                w.writeString(m.mSkill);
                w.write(m.mLevel);
                w.write(m.mLevelUp);
            }

            void operator()(const Choice& m) const
            {
                w.write(static_cast<std::uint8_t>(Type::Choice));
                w.writeString(m.mText);
                w.write(static_cast<std::uint8_t>(m.mButtons.size()));
                for (const std::string& button : m.mButtons)
                    w.writeString(button);
            }

            void operator()(const PhaseState& m) const
            {
                w.write(static_cast<std::uint8_t>(Type::PhaseState));
                w.write(static_cast<std::uint32_t>(m.mObjects.size()));
                for (const auto& [refNum, enabled] : m.mObjects)
                {
                    writeRefNum(w, refNum);
                    w.write(enabled);
                }
                w.write(static_cast<std::uint32_t>(m.mLocks.size()));
                for (const PhaseState::Lock& lock : m.mLocks)
                {
                    writeRefNum(w, lock.mRefNum);
                    w.write(lock.mLevel);
                    w.write(lock.mLocked);
                    w.write(lock.mDisarmed);
                }
            }

            void operator()(const LockStates& m) const
            {
                w.write(static_cast<std::uint8_t>(Type::LockStates));
                w.write(static_cast<std::uint32_t>(m.mLocks.size()));
                for (const PhaseState::Lock& lock : m.mLocks)
                {
                    writeRefNum(w, lock.mRefNum);
                    w.write(lock.mLevel);
                    w.write(lock.mLocked);
                    w.write(lock.mDisarmed);
                }
            }

            void operator()(const JournalState& m) const
            {
                w.write(static_cast<std::uint8_t>(Type::JournalState));
                w.writeBlob(m.mRecords);
            }

            void operator()(const AccountInfo& m) const
            {
                w.write(static_cast<std::uint8_t>(Type::AccountInfo));
                w.write(static_cast<std::uint8_t>(m.mCharacters.size()));
                for (const std::string& name : m.mCharacters)
                    w.writeString(name);
                w.writeString(m.mNotice);
            }

            void operator()(const PlayerJoined& m) const
            {
                w.write(static_cast<std::uint8_t>(Type::PlayerJoined));
                w.write(m.mPlayerId);
                w.writeString(m.mName);
                writeVec3(w, m.mPosition);
                w.write(m.mYaw);
                w.writeString(m.mRace);
                w.writeString(m.mHead);
                w.writeString(m.mHair);
                w.write(m.mFemale);
            }

            void operator()(const PlayerAppearance& m) const
            {
                w.write(static_cast<std::uint8_t>(Type::PlayerAppearance));
                w.write(m.mPlayerId);
                w.writeString(m.mRace);
                w.writeString(m.mHead);
                w.writeString(m.mHair);
                w.write(m.mFemale);
                w.writeString(m.mBirthsign);
                w.writeString(m.mName);
            }

            void operator()(const ChargenMenu& m) const
            {
                w.write(static_cast<std::uint8_t>(Type::ChargenMenu));
                w.write(m.mMode);
            }

            void operator()(const ControlState& m) const
            {
                w.write(static_cast<std::uint8_t>(Type::ControlState));
                w.write(m.mChargen);
                w.write(m.mAllowedWindows);
                w.write(static_cast<std::uint16_t>(m.mSwitches.size()));
                for (const auto& [name, enabled] : m.mSwitches)
                {
                    w.writeString(name);
                    w.write(enabled);
                }
            }

            void operator()(const PlayerLeft& m) const
            {
                w.write(static_cast<std::uint8_t>(Type::PlayerLeft));
                w.write(m.mPlayerId);
            }

            void operator()(const Snapshot& m) const
            {
                w.write(static_cast<std::uint8_t>(Type::Snapshot));
                w.write(m.mTick);
                w.write(m.mAckedInput);
                writeVec3(w, m.mPosition);
                w.write(m.mYaw);
                w.writeString(m.mCell);
                w.write(m.mTeleports);
                w.write(m.mStats.mHealth);
                w.write(m.mStats.mHealthBase);
                w.write(m.mStats.mMagicka);
                w.write(m.mStats.mMagickaBase);
                w.write(m.mStats.mFatigue);
                w.write(m.mStats.mFatigueBase);
                w.write(m.mDead);
                w.write(m.mReactions);
                w.write(static_cast<std::uint16_t>(m.mPlayers.size()));
                for (const PlayerState& p : m.mPlayers)
                {
                    w.write(p.mPlayerId);
                    writeVec3(w, p.mPosition);
                    w.write(p.mYaw);
                    w.write(p.mForward);
                    w.write(p.mRight);
                    w.write(p.mFlags);
                    w.write(p.mStance);
                    w.write(p.mHealth);
                    w.write(p.mPitch);
                    if (p.mStance == 2)
                        w.writeString(p.mSpell);
                    w.write(p.mAttacks);
                }
                w.write(static_cast<std::uint16_t>(m.mActors.size()));
                for (const ActorState& a : m.mActors)
                {
                    w.write(a.mRefNum.mIndex);
                    w.write(a.mRefNum.mContentFile);
                    writeVec3(w, a.mPosition);
                    w.write(a.mYaw);
                    w.write(a.mHealth);
                    w.write(a.mFlags);
                    w.write(a.mStance);
                    w.write(a.mPitch);
                    if (a.mStance == 2)
                        w.writeString(a.mSpell);
                    w.write(a.mIdle);
                }
                w.write(static_cast<std::uint16_t>(m.mDoors.size()));
                for (const DoorState& d : m.mDoors)
                {
                    w.write(d.mRefNum.mIndex);
                    w.write(d.mRefNum.mContentFile);
                    w.write(d.mState);
                    w.write(d.mYaw);
                }
            }

            void operator()(const InventoryState& m) const
            {
                w.write(static_cast<std::uint8_t>(Type::InventoryState));
                w.write(static_cast<std::uint16_t>(m.mItems.size()));
                for (const InventoryItem& item : m.mItems)
                {
                    w.writeString(item.mRecord);
                    w.write(item.mCount);
                    w.write(item.mSlot);
                    writeItemState(w, item);
                }
            }

            void operator()(const CharacterStats& m) const
            {
                w.write(static_cast<std::uint8_t>(Type::CharacterStats));
                w.write(m.mLevel);
                w.writeString(m.mClass);
                for (const auto* list : { &m.mAttributes, &m.mSkills })
                {
                    w.write(static_cast<std::uint16_t>(list->size()));
                    for (const StatValue& v : *list)
                    {
                        w.writeString(v.mId);
                        w.write(v.mBase);
                        w.write(v.mIncreases);
                        w.write(v.mDamage);
                    }
                }
                w.write(static_cast<std::uint16_t>(m.mSpells.size()));
                for (const std::string& spell : m.mSpells)
                    w.writeString(spell);
                w.write(m.mBounty);
                w.write(m.mLevelProgress);
            }

            void operator()(const WorldSound& m) const
            {
                w.write(static_cast<std::uint8_t>(Type::WorldSound));
                w.write(m.mAttach);
                writeRefNum(w, m.mObject);
                w.write(m.mPlayerId);
                writeVec3(w, m.mPosition);
                w.writeString(m.mSound);
                w.writeString(m.mFile);
                w.write(m.mVolume);
                w.write(m.mPitch);
                w.write(m.mVoice);
                w.writeString(m.mSubtitle);
                w.write(m.mLoop);
                w.write(m.mMode);
            }

            void operator()(const ActorEquipment& m) const
            {
                w.write(static_cast<std::uint8_t>(Type::ActorEquipment));
                writeRefNum(w, m.mActor);
                w.write(static_cast<std::uint16_t>(m.mItems.size()));
                for (const InventoryItem& item : m.mItems)
                {
                    w.writeString(item.mRecord);
                    w.write(item.mSlot);
                }
            }

            void operator()(const PlayerActiveSpells& m) const
            {
                w.write(static_cast<std::uint8_t>(Type::PlayerActiveSpells));
                w.write(static_cast<std::uint16_t>(m.mSpells.size()));
                for (const ActiveSpellState& spell : m.mSpells)
                {
                    w.writeString(spell.mId);
                    w.writeString(spell.mSource);
                    w.writeString(spell.mName);
                    w.write(spell.mFlags);
                    w.write(static_cast<std::uint16_t>(spell.mEffects.size()));
                    for (const ActiveEffectState& effect : spell.mEffects)
                    {
                        w.writeString(effect.mEffectId);
                        w.writeString(effect.mArg);
                        w.write(effect.mMagnitude);
                        w.write(effect.mDuration);
                        w.write(effect.mTimeLeft);
                        w.write(effect.mIndex);
                    }
                }
            }

            void operator()(const ActorEffect& m) const
            {
                w.write(static_cast<std::uint8_t>(Type::ActorEffect));
                w.write(m.mAttach);
                writeRefNum(w, m.mObject);
                w.write(m.mPlayerId);
                w.write(m.mRemove);
                w.writeString(m.mModel);
                w.writeString(m.mEffectId);
                w.writeString(m.mBone);
                w.writeString(m.mTexture);
                w.write(m.mLoop);
                w.write(m.mAmbientLight);
            }

            void operator()(const WorldEffect& m) const
            {
                w.write(static_cast<std::uint8_t>(Type::WorldEffect));
                w.writeString(m.mModel);
                w.writeString(m.mTexture);
                writeVec3(w, m.mPosition);
                w.write(m.mScale);
                w.write(m.mMagic);
                w.write(m.mAmbientLight);
            }

            void operator()(const PlayerEquipment& m) const
            {
                w.write(static_cast<std::uint8_t>(Type::PlayerEquipment));
                w.write(m.mPlayerId);
                w.write(static_cast<std::uint16_t>(m.mItems.size()));
                for (const InventoryItem& item : m.mItems)
                {
                    w.writeString(item.mRecord);
                    w.write(item.mSlot);
                }
            }

            void operator()(const ContainerContents& m) const
            {
                w.write(static_cast<std::uint8_t>(Type::ContainerContents));
                writeRefNum(w, m.mContainer);
                w.write(m.mLocked);
                w.write(static_cast<std::uint16_t>(m.mItems.size()));
                for (const InventoryItem& item : m.mItems)
                {
                    w.writeString(item.mRecord);
                    w.write(item.mCount);
                    writeItemState(w, item);
                }
            }

            void operator()(const ObjectPlaced& m) const
            {
                w.write(static_cast<std::uint8_t>(Type::ObjectPlaced));
                writeRefNum(w, m.mRefNum);
                w.writeString(m.mRecord);
                w.write(m.mCount);
                writeVec3(w, m.mPosition);
                w.write(m.mYaw);
                w.write(m.mRotX);
                w.write(m.mRotY);
                w.write(m.mScale);
                w.writeString(m.mCell);
                w.write(m.mYours);
                writeRefNum(w, m.mLocalObject);
                w.write(m.mCharge);
                w.write(m.mEnchantCharge);
                w.writeString(m.mSoul);
            }

            void operator()(const ObjectsRemoved& m) const
            {
                w.write(static_cast<std::uint8_t>(Type::ObjectsRemoved));
                w.write(static_cast<std::uint16_t>(m.mObjects.size()));
                for (const RefNum& refNum : m.mObjects)
                {
                    w.write(refNum.mIndex);
                    w.write(refNum.mContentFile);
                }
            }

            void operator()(const ResetTimes& m) const
            {
                w.write(static_cast<std::uint8_t>(Type::ResetTimes));
                w.write(static_cast<std::uint16_t>(m.mCells.size()));
                for (const ResetTimes::Cell& cell : m.mCells)
                {
                    w.writeString(cell.mCell);
                    w.write(cell.mSeconds);
                }
                w.write(static_cast<std::uint16_t>(m.mObjects.size()));
                for (const ResetTimes::Object& object : m.mObjects)
                {
                    writeRefNum(w, object.mRefNum);
                    w.write(object.mSeconds);
                }
            }

            void operator()(const JailSentence& m) const
            {
                w.write(static_cast<std::uint8_t>(Type::JailSentence));
                w.write(m.mDays);
                w.write(static_cast<std::uint16_t>(m.mSkills.size()));
                for (const JailSentence::Skill& skill : m.mSkills)
                {
                    w.write(skill.mSkill);
                    w.write(skill.mValue);
                    w.write(skill.mChange);
                }
            }

            void operator()(const ObjectsRestored& m) const
            {
                w.write(static_cast<std::uint8_t>(Type::ObjectsRestored));
                w.write(static_cast<std::uint16_t>(m.mObjects.size()));
                for (const RefNum& refNum : m.mObjects)
                {
                    w.write(refNum.mIndex);
                    w.write(refNum.mContentFile);
                }
            }
        };
    }

    std::vector<std::byte> encode(const ClientMessage& message)
    {
        Writer w;
        std::visit(ClientEncoder{ w }, message);
        return w.take();
    }

    std::vector<std::byte> encode(const ServerMessage& message)
    {
        if (const auto* snapshot = std::get_if<Snapshot>(&message))
        {
            if (snapshot->mPlayers.size() > maxSnapshotPlayers || snapshot->mActors.size() > maxSnapshotActors
                || snapshot->mDoors.size() > maxSnapshotDoors)
                throw std::length_error("snapshot too large for the wire format");
        }
        if (const auto* contents = std::get_if<ContainerContents>(&message))
        {
            if (contents->mItems.size() > maxInventoryItems)
                throw std::length_error("container too large for the wire format");
        }
        if (const auto* inventory = std::get_if<InventoryState>(&message))
        {
            if (inventory->mItems.size() > maxInventoryItems)
                throw std::length_error("inventory too large for the wire format");
        }
        if (const auto* removed = std::get_if<ObjectsRemoved>(&message))
        {
            if (removed->mObjects.size() > maxRemovedObjects)
                throw std::length_error("too many removed objects for one message");
        }
        if (const auto* times = std::get_if<ResetTimes>(&message))
        {
            if (times->mCells.size() > maxRemovedObjects || times->mObjects.size() > maxRemovedObjects)
                throw std::length_error("too many cells or objects for one message");
            for (const ResetTimes::Cell& cell : times->mCells)
                if (cell.mCell.size() > maxRecordIdLength)
                    throw std::length_error("cell id too long for the wire format");
        }
        if (const auto* jail = std::get_if<JailSentence>(&message))
        {
            if (jail->mSkills.size() > maxRemovedObjects)
                throw std::length_error("too many skill changes for one message");
        }
        if (const auto* restored = std::get_if<ObjectsRestored>(&message))
        {
            if (restored->mObjects.size() > maxRemovedObjects)
                throw std::length_error("too many restored objects for one message");
        }
        Writer w;
        std::visit(ServerEncoder{ w }, message);
        return w.take();
    }

    ClientMessage decodeClient(std::span<const std::byte> bytes)
    {
        Reader r(bytes);
        ClientMessage result;
        switch (static_cast<Type>(r.read<std::uint8_t>()))
        {
            case Type::Hello:
            {
                Hello m;
                m.mVersion = r.read<std::uint16_t>();
                m.mName = r.readString(maxNameLength);
                const std::size_t count = r.readCount(maxContentFiles);
                m.mContentFiles.reserve(count);
                for (std::size_t i = 0; i < count; ++i)
                    m.mContentFiles.push_back(r.readString(maxContentFileName));
                m.mAccount = r.readString(maxNameLength);
                m.mPassword = r.readString(maxPasswordLength);
                m.mDeleteCharacter = r.readString(maxNameLength);
                result = std::move(m);
                break;
            }
            case Type::Input:
            {
                Input m;
                m.mSequence = r.read<std::uint32_t>();
                m.mYaw = r.read<float>();
                m.mPitch = r.read<float>();
                m.mForward = readUnit(r);
                m.mRight = readUnit(r);
                m.mFlags = r.read<std::uint8_t>();
                m.mJumps = r.read<std::uint8_t>();
                m.mTeleports = r.read<std::uint8_t>();
                m.mStance = r.read<std::uint8_t>();
                if (m.mStance > 2)
                    throw DecodeError("stance out of range");
                m.mAttacks = r.read<std::uint8_t>();
                m.mPosition = readVec3(r);
                if (!std::isfinite(m.mPosition.mX) || !std::isfinite(m.mPosition.mY) || !std::isfinite(m.mPosition.mZ))
                    throw DecodeError("position not finite");
                result = m;
                break;
            }
            case Type::Activate:
            {
                Activate m;
                m.mTarget.mIndex = r.read<std::uint32_t>();
                m.mTarget.mContentFile = r.read<std::int32_t>();
                m.mTake = r.read<std::uint8_t>();
                result = m;
                break;
            }
            case Type::Talk:
                result = Talk{ readRefNum(r) };
                break;
            case Type::TestConsole:
                result = TestConsole{ r.readString(maxReasonLength) };
                break;
            case Type::ChoiceAnswer:
                result = ChoiceAnswer{ r.read<std::int32_t>() };
                break;
            case Type::UseTool:
                result = UseTool{ readRefNum(r) };
                break;
            case Type::Rest:
            {
                Rest m;
                m.mHours = r.read<std::uint8_t>();
                m.mSleep = r.read<std::uint8_t>();
                result = m;
                break;
            }
            case Type::ClientMapPiece:
                result = readMapPiece(r);
                break;
            case Type::Trade:
            {
                Trade m;
                m.mMerchant = readRefNum(r);
                m.mBalance = r.read<std::int32_t>();
                for (std::vector<InventoryItem>* items : { &m.mBought, &m.mSold })
                {
                    items->resize(r.readCount(maxInventoryItems));
                    for (InventoryItem& item : *items)
                    {
                        item.mRecord = r.readString(maxRecordIdLength);
                        item.mCount = r.read<std::int32_t>();
                        readItemState(r, item);
                        if (item.mCount <= 0)
                            throw DecodeError("traded count out of range");
                    }
                }
                result = std::move(m);
                break;
            }
            case Type::ChargenChoice:
            {
                ChargenChoice m;
                m.mKind = r.read<std::uint8_t>();
                m.mRace = r.readString(maxRecordIdLength);
                m.mHead = r.readString(maxRecordIdLength);
                m.mHair = r.readString(maxRecordIdLength);
                m.mFemale = r.read<std::uint8_t>();
                m.mId = r.readString(maxRecordIdLength);
                m.mName = r.readString(maxNameLength);
                m.mDescription = r.readString(maxDialogueText);
                m.mSpecialization = r.read<std::int32_t>();
                for (std::vector<std::string>* list : { &m.mAttributes, &m.mMajorSkills, &m.mMinorSkills })
                {
                    list->resize(r.readCount(8));
                    for (std::string& id : *list)
                        id = r.readString(maxRecordIdLength);
                }
                result = std::move(m);
                break;
            }
            case Type::ServiceUse:
            {
                ServiceUse m;
                m.mActor = readRefNum(r);
                m.mService = r.read<std::uint8_t>();
                m.mId = r.readString(maxCellIdLength);
                m.mItem.mRecord = r.readString(maxRecordIdLength);
                m.mItem.mCount = r.read<std::int32_t>();
                readItemState(r, m.mItem);
                m.mName = r.readString(maxTopicLength);
                m.mEffects.resize(r.readCount(maxMagicEffects));
                for (MagicEffect& effect : m.mEffects)
                {
                    effect.mEffect = r.readString(maxRecordIdLength);
                    effect.mSkill = r.readString(maxRecordIdLength);
                    effect.mAttribute = r.readString(maxRecordIdLength);
                    effect.mRange = r.read<std::int32_t>();
                    effect.mArea = r.read<std::int32_t>();
                    effect.mDuration = r.read<std::int32_t>();
                    effect.mMagnitudeMin = r.read<std::int32_t>();
                    effect.mMagnitudeMax = r.read<std::int32_t>();
                }
                m.mGem.mRecord = r.readString(maxRecordIdLength);
                m.mGem.mCount = r.read<std::int32_t>();
                readItemState(r, m.mGem);
                m.mCastStyle = r.read<std::int32_t>();
                m.mIngredients.resize(r.readCount(4));
                for (InventoryItem& item : m.mIngredients)
                {
                    item.mRecord = r.readString(maxRecordIdLength);
                    item.mCount = r.read<std::int32_t>();
                    readItemState(r, item);
                }
                m.mCount = r.read<std::int32_t>();
                if (m.mCount < 0 || m.mCount > 1000) // 0: nothing to brew yet, stock still says why
                    throw DecodeError("brew count out of range");
                result = std::move(m);
                break;
            }
            case Type::LevelUp:
            {
                LevelUp m;
                const std::size_t count = r.read<std::uint8_t>();
                if (count > maxCharacterStats)
                    throw DecodeError("too many attributes");
                for (std::size_t i = 0; i < count; ++i)
                    m.mAttributes.push_back(r.readString(maxRecordIdLength));
                result = std::move(m);
                break;
            }
            case Type::DialogueAction:
            {
                DialogueAction m;
                m.mKind = r.read<std::uint8_t>();
                if (m.mKind > DialogueAction::sPersuade)
                    throw DecodeError("unknown dialogue action");
                m.mTopic = r.readString(maxTopicLength);
                m.mChoice = r.read<std::int32_t>();
                result = std::move(m);
                break;
            }
            case Type::UseItem:
                result = UseItem{ r.readString(maxRecordIdLength) };
                break;
            case Type::Unequip:
            {
                Unequip m;
                m.mSlot = r.read<std::int8_t>();
                if (m.mSlot < 0 || m.mSlot > 31)
                    throw DecodeError("slot out of range");
                result = m;
                break;
            }
            case Type::ContainerMove:
            {
                ContainerMove m;
                m.mContainer = readRefNum(r);
                m.mRecord = r.readString(maxRecordIdLength);
                m.mCount = r.read<std::int32_t>();
                m.mTake = r.read<std::uint8_t>();
                if (m.mCount <= 0 || m.mTake > 1)
                    throw DecodeError("container move out of range");
                result = std::move(m);
                break;
            }
            case Type::SelectMagic:
            {
                SelectMagic m;
                m.mSpell = r.readString(maxRecordIdLength);
                m.mItem = r.readString(maxRecordIdLength);
                result = std::move(m);
                break;
            }
            case Type::ContainerClose:
                result = ContainerClose{ readRefNum(r) };
                break;
            case Type::Drop:
            {
                Drop m;
                m.mRecord = r.readString(maxRecordIdLength);
                m.mCount = r.read<std::int32_t>();
                if (m.mCount <= 0)
                    throw DecodeError("drop count out of range");
                m.mPosition = readVec3(r);
                m.mYaw = r.read<float>();
                m.mLocalObject = readRefNum(r);
                m.mCharge = r.read<std::int32_t>();
                m.mEnchantCharge = r.read<float>();
                m.mSoul = r.readString(maxRecordIdLength);
                result = std::move(m);
                break;
            }
            default:
                throw DecodeError("unknown client message");
        }
        r.expectEnd();
        return result;
    }

    ServerMessage decodeServer(std::span<const std::byte> bytes)
    {
        Reader r(bytes);
        ServerMessage result;
        switch (static_cast<Type>(r.read<std::uint8_t>()))
        {
            case Type::Welcome:
            {
                Welcome m;
                m.mPlayerId = r.read<std::uint32_t>();
                m.mTickRate = r.read<float>();
                m.mPosition = readVec3(r);
                m.mYaw = r.read<float>();
                m.mCell = r.readString(maxCellIdLength);
                result = m;
                break;
            }
            case Type::Reject:
                result = Reject{ r.readString(maxReasonLength) };
                break;
            case Type::DialogueReply:
            {
                DialogueReply m;
                m.mActor = readRefNum(r);
                m.mStatus = r.read<std::uint8_t>();
                const std::size_t responses = r.read<std::uint8_t>();
                if (responses > maxDialogueResponses)
                    throw DecodeError("too many responses");
                for (std::size_t i = 0; i < responses; ++i)
                {
                    DialogueReply::Response response;
                    response.mTitle = r.readString(maxTopicLength);
                    response.mText = r.readString(maxDialogueText);
                    m.mResponses.push_back(std::move(response));
                }
                const std::size_t topics = r.read<std::uint16_t>();
                if (topics > maxDialogueTopics)
                    throw DecodeError("too many topics");
                for (std::size_t i = 0; i < topics; ++i)
                {
                    DialogueReply::Topic topic;
                    topic.mName = r.readString(maxTopicLength);
                    topic.mFlags = r.read<std::uint8_t>();
                    m.mTopics.push_back(std::move(topic));
                }
                const std::size_t choices = r.read<std::uint8_t>();
                if (choices > maxDialogueChoices)
                    throw DecodeError("too many choices");
                for (std::size_t i = 0; i < choices; ++i)
                {
                    std::string text = r.readString(maxDialogueText);
                    const std::int32_t id = r.read<std::int32_t>();
                    m.mChoices.emplace_back(std::move(text), id);
                }
                m.mGoodbye = r.read<std::uint8_t>();
                m.mDisposition = r.read<std::int32_t>();
                m.mCrimeDisposition = r.read<std::int32_t>();
                m.mGold = r.read<std::int32_t>();
                result = std::move(m);
                break;
            }
            case Type::Notice:
                result = Notice{ r.readString(maxReasonLength) };
                break;
            case Type::RestMenu:
                result = RestMenu{ readRefNum(r) };
                break;
            case Type::LevelUpReady:
                result = LevelUpReady{};
                break;
            case Type::ServerMapPiece:
                result = readMapPiece(r);
                break;
            case Type::ServiceOpen:
            {
                ServiceOpen m;
                m.mActor = readRefNum(r);
                m.mService = r.read<std::uint8_t>();
                m.mGoods.resize(r.readCount(maxInventoryItems));
                for (InventoryItem& item : m.mGoods)
                {
                    item.mRecord = r.readString(maxRecordIdLength);
                    item.mCount = r.read<std::int32_t>();
                    readItemState(r, item);
                    if (item.mCount <= 0)
                        throw DecodeError("goods count out of range");
                }
                m.mGold = r.read<std::int32_t>();
                result = std::move(m);
                break;
            }
            case Type::ServiceDone:
            {
                ServiceDone m;
                m.mActor = readRefNum(r);
                m.mService = r.read<std::uint8_t>();
                m.mDone = r.read<std::uint8_t>();
                m.mId = r.readString(maxCellIdLength);
                result = std::move(m);
                break;
            }
            case Type::WorldClock:
            {
                WorldClock m;
                m.mYear = r.read<std::int32_t>();
                m.mMonth = r.read<std::int32_t>();
                m.mDay = r.read<std::int32_t>();
                m.mDaysPassed = r.read<std::int32_t>();
                m.mHour = r.read<float>();
                m.mTimeScale = r.read<float>();
                if (!(m.mHour >= 0.f && m.mHour < 24.f) || !(m.mTimeScale >= 0.f && m.mTimeScale <= 10000.f))
                    throw DecodeError("clock out of range");
                m.mWeather.resize(r.readCount(maxRegions));
                for (WorldClock::RegionWeather& weather : m.mWeather)
                {
                    weather.mRegion = r.readString(maxRecordIdLength);
                    weather.mWeather = r.readString(maxRecordIdLength);
                }
                result = std::move(m);
                break;
            }
            case Type::PickpocketState:
            {
                PickpocketState m;
                m.mActor = readRefNum(r);
                m.mOpen = r.read<std::uint8_t>();
                m.mItems.resize(r.readCount(maxInventoryItems));
                for (InventoryItem& item : m.mItems)
                {
                    item.mRecord = r.readString(maxRecordIdLength);
                    item.mCount = r.read<std::int32_t>();
                    readItemState(r, item);
                    if (item.mCount <= 0)
                        throw DecodeError("pickpocket count out of range");
                }
                result = std::move(m);
                break;
            }
            case Type::Records:
            {
                Records m;
                m.mRecords.resize(r.readCount(maxRecordsPerMessage));
                for (std::vector<std::byte>& record : m.mRecords)
                    record = r.readBlob(maxPackedRecord);
                result = std::move(m);
                break;
            }
            case Type::TradeResult:
            {
                TradeResult m;
                m.mMerchant = readRefNum(r);
                m.mAccepted = r.read<std::uint8_t>();
                m.mGold = r.read<std::int32_t>();
                result = m;
                break;
            }
            case Type::Rested:
            {
                Rested m;
                m.mHours = r.read<std::uint8_t>();
                if (m.mHours < 1 || m.mHours > 24)
                    throw DecodeError("rest hours out of range");
                m.mLevelUp = r.read<std::uint8_t>();
                result = m;
                break;
            }
            case Type::CastOutcome:
            {
                CastOutcome m;
                m.mAttach = r.read<std::uint8_t>();
                m.mObject = readRefNum(r);
                m.mPlayerId = r.read<std::uint32_t>();
                m.mSucceeded = r.read<std::uint8_t>();
                result = std::move(m);
                break;
            }
            case Type::SkillRaised:
            {
                SkillRaised m;
                m.mSkill = r.readString(maxRecordIdLength);
                m.mLevel = r.read<std::int32_t>();
                m.mLevelUp = r.read<std::uint8_t>();
                result = std::move(m);
                break;
            }
            case Type::ObjectMoves:
            {
                ObjectMoves m;
                const std::size_t count = r.read<std::uint16_t>();
                if (count > maxObjectMoves)
                    throw DecodeError("too many moved objects");
                m.mObjects.resize(count);
                for (ObjectMove& object : m.mObjects)
                {
                    object.mRefNum = readRefNum(r);
                    object.mPosition = readVec3(r);
                    object.mRotation = readVec3(r);
                    for (float& value : object.mAttitude)
                        value = r.read<float>();
                }
                result = std::move(m);
                break;
            }
            case Type::Choice:
            {
                Choice m;
                m.mText = r.readString(maxDialogueText);
                const std::size_t buttons = r.read<std::uint8_t>();
                if (buttons > maxDialogueChoices)
                    throw DecodeError("too many buttons");
                for (std::size_t i = 0; i < buttons; ++i)
                    m.mButtons.push_back(r.readString(maxTopicLength));
                result = std::move(m);
                break;
            }
            case Type::PhaseState:
            {
                PhaseState m;
                const std::size_t count = r.read<std::uint32_t>();
                if (count > maxPhaseObjects)
                    throw DecodeError("too many phase objects");
                m.mObjects.reserve(count);
                for (std::size_t i = 0; i < count; ++i)
                {
                    const RefNum refNum = readRefNum(r);
                    m.mObjects.emplace_back(refNum, r.read<std::uint8_t>());
                }
                const std::size_t locks = r.read<std::uint32_t>();
                if (locks > maxPhaseObjects)
                    throw DecodeError("too many phase locks");
                m.mLocks.reserve(locks);
                for (std::size_t i = 0; i < locks; ++i)
                {
                    PhaseState::Lock lock;
                    lock.mRefNum = readRefNum(r);
                    lock.mLevel = r.read<std::int32_t>();
                    lock.mLocked = r.read<std::uint8_t>();
                    lock.mDisarmed = r.read<std::uint8_t>();
                    m.mLocks.push_back(lock);
                }
                result = std::move(m);
                break;
            }
            case Type::JournalState:
                result = JournalState{ r.readBlob(maxJournalBytes) };
                break;
            case Type::LockStates:
            {
                LockStates m;
                const std::size_t count = r.read<std::uint32_t>();
                if (count > maxPhaseObjects)
                    throw DecodeError("too many locks");
                m.mLocks.reserve(count);
                for (std::size_t i = 0; i < count; ++i)
                {
                    PhaseState::Lock lock;
                    lock.mRefNum = readRefNum(r);
                    lock.mLevel = r.read<std::int32_t>();
                    lock.mLocked = r.read<std::uint8_t>();
                    lock.mDisarmed = r.read<std::uint8_t>();
                    m.mLocks.push_back(lock);
                }
                result = std::move(m);
                break;
            }
            case Type::AccountInfo:
            {
                AccountInfo m;
                const std::size_t count = r.read<std::uint8_t>();
                if (count > maxCharactersPerAccount)
                    throw DecodeError("too many characters");
                for (std::size_t i = 0; i < count; ++i)
                    m.mCharacters.push_back(r.readString(maxNameLength));
                m.mNotice = r.readString(maxReasonLength);
                result = std::move(m);
                break;
            }
            case Type::PlayerJoined:
            {
                PlayerJoined m;
                m.mPlayerId = r.read<std::uint32_t>();
                m.mName = r.readString(maxNameLength);
                m.mPosition = readVec3(r);
                m.mYaw = r.read<float>();
                m.mRace = r.readString(maxRecordIdLength);
                m.mHead = r.readString(maxRecordIdLength);
                m.mHair = r.readString(maxRecordIdLength);
                m.mFemale = r.read<std::uint8_t>();
                result = std::move(m);
                break;
            }
            case Type::PlayerAppearance:
            {
                PlayerAppearance m;
                m.mPlayerId = r.read<std::uint32_t>();
                m.mRace = r.readString(maxRecordIdLength);
                m.mHead = r.readString(maxRecordIdLength);
                m.mHair = r.readString(maxRecordIdLength);
                m.mFemale = r.read<std::uint8_t>();
                m.mBirthsign = r.readString(maxRecordIdLength);
                m.mName = r.readString(maxNameLength);
                result = std::move(m);
                break;
            }
            case Type::ChargenMenu:
                result = ChargenMenu{ r.read<std::uint8_t>() };
                break;
            case Type::ControlState:
            {
                ControlState m;
                m.mChargen = r.read<std::uint8_t>();
                m.mAllowedWindows = r.read<std::uint32_t>();
                m.mSwitches.resize(r.readCount(64));
                for (auto& [name, enabled] : m.mSwitches)
                {
                    name = r.readString(maxRecordIdLength);
                    enabled = r.read<std::uint8_t>();
                }
                result = std::move(m);
                break;
            }
            case Type::PlayerLeft:
                result = PlayerLeft{ r.read<std::uint32_t>() };
                break;
            case Type::Snapshot:
            {
                Snapshot m;
                m.mTick = r.read<std::uint32_t>();
                m.mAckedInput = r.read<std::uint32_t>();
                m.mPosition = readVec3(r);
                m.mYaw = r.read<float>();
                m.mCell = r.readString(maxCellIdLength);
                m.mTeleports = r.read<std::uint8_t>();
                m.mStats.mHealth = r.read<float>();
                m.mStats.mHealthBase = r.read<float>();
                m.mStats.mMagicka = r.read<float>();
                m.mStats.mMagickaBase = r.read<float>();
                m.mStats.mFatigue = r.read<float>();
                m.mStats.mFatigueBase = r.read<float>();
                m.mDead = r.read<std::uint8_t>();
                m.mReactions = r.read<std::uint8_t>();
                const std::size_t players = r.readCount(maxSnapshotPlayers);
                m.mPlayers.resize(players);
                for (PlayerState& p : m.mPlayers)
                {
                    p.mPlayerId = r.read<std::uint32_t>();
                    p.mPosition = readVec3(r);
                    p.mYaw = r.read<float>();
                    p.mForward = readUnit(r);
                    p.mRight = readUnit(r);
                    p.mFlags = r.read<std::uint8_t>();
                    p.mStance = r.read<std::uint8_t>();
                    p.mHealth = r.read<std::uint8_t>();
                    p.mPitch = r.read<float>();
                    if (p.mStance == 2)
                        p.mSpell = r.readString(maxRecordIdLength);
                    p.mAttacks = r.read<std::uint8_t>();
                    if (p.mStance > 2)
                        throw DecodeError("stance out of range");
                }
                const std::size_t actors = r.readCount(maxSnapshotActors);
                m.mActors.resize(actors);
                for (ActorState& a : m.mActors)
                {
                    a.mRefNum.mIndex = r.read<std::uint32_t>();
                    a.mRefNum.mContentFile = r.read<std::int32_t>();
                    a.mPosition = readVec3(r);
                    a.mYaw = r.read<float>();
                    a.mHealth = r.read<std::uint8_t>();
                    a.mFlags = r.read<std::uint8_t>();
                    a.mStance = r.read<std::uint8_t>();
                    a.mPitch = r.read<float>();
                    if (a.mStance > 2)
                        throw DecodeError("stance out of range");
                    if (a.mStance == 2)
                        a.mSpell = r.readString(maxRecordIdLength);
                    a.mIdle = r.read<std::uint8_t>();
                    if (a.mIdle > 9)
                        throw DecodeError("idle out of range");
                }
                const std::size_t doors = r.readCount(maxSnapshotDoors);
                m.mDoors.resize(doors);
                for (DoorState& d : m.mDoors)
                {
                    d.mRefNum.mIndex = r.read<std::uint32_t>();
                    d.mRefNum.mContentFile = r.read<std::int32_t>();
                    d.mState = r.read<std::uint8_t>();
                    if (d.mState > 2)
                        throw DecodeError("door state out of range");
                    d.mYaw = r.read<float>();
                }
                result = std::move(m);
                break;
            }
            case Type::InventoryState:
            {
                InventoryState m;
                const std::size_t items = r.readCount(maxInventoryItems);
                m.mItems.resize(items);
                for (InventoryItem& item : m.mItems)
                {
                    item.mRecord = r.readString(maxRecordIdLength);
                    item.mCount = r.read<std::int32_t>();
                    item.mSlot = r.read<std::int8_t>();
                    readItemState(r, item);
                    if (item.mCount <= 0 || item.mSlot < -1 || item.mSlot > 31)
                        throw DecodeError("inventory item out of range");
                }
                result = std::move(m);
                break;
            }
            case Type::CharacterStats:
            {
                CharacterStats m;
                m.mLevel = r.read<std::int32_t>();
                m.mClass = r.readString(maxRecordIdLength);
                for (auto* list : { &m.mAttributes, &m.mSkills })
                {
                    list->resize(r.readCount(maxCharacterStats));
                    for (StatValue& v : *list)
                    {
                        v.mId = r.readString(maxRecordIdLength);
                        v.mBase = r.read<float>();
                        v.mIncreases = r.read<std::int32_t>();
                        v.mDamage = r.read<float>();
                        if (!std::isfinite(v.mDamage))
                            throw DecodeError("stat damage out of range");
                    }
                }
                m.mSpells.resize(r.readCount(maxSpells));
                for (std::string& spell : m.mSpells)
                    spell = r.readString(maxRecordIdLength);
                m.mBounty = r.read<std::int32_t>();
                m.mLevelProgress = r.read<std::int32_t>();
                result = std::move(m);
                break;
            }
            case Type::WorldSound:
            {
                WorldSound m;
                m.mAttach = r.read<std::uint8_t>();
                if (m.mAttach > 2)
                    throw DecodeError("sound attachment out of range");
                m.mObject = readRefNum(r);
                m.mPlayerId = r.read<std::uint32_t>();
                m.mPosition = readVec3(r);
                m.mSound = r.readString(maxRecordIdLength);
                m.mFile = r.readString(maxPathLength);
                m.mVolume = r.read<float>();
                m.mPitch = r.read<float>();
                m.mVoice = r.read<std::uint8_t>();
                m.mSubtitle = r.readString(maxDialogueText);
                m.mLoop = r.read<std::uint8_t>();
                if (m.mLoop > 2)
                    throw DecodeError("sound loop out of range");
                m.mMode = r.read<std::uint8_t>();
                result = std::move(m);
                break;
            }
            case Type::ActorEquipment:
            {
                ActorEquipment m;
                m.mActor = readRefNum(r);
                m.mItems.resize(r.readCount(maxEquipmentSlots));
                for (InventoryItem& item : m.mItems)
                {
                    item.mRecord = r.readString(maxRecordIdLength);
                    item.mCount = 1;
                    item.mSlot = r.read<std::int8_t>();
                }
                result = std::move(m);
                break;
            }
            case Type::PlayerActiveSpells:
            {
                PlayerActiveSpells m;
                m.mSpells.resize(r.readCount(maxActiveSpells));
                for (ActiveSpellState& spell : m.mSpells)
                {
                    spell.mId = r.readString(maxRecordIdLength);
                    spell.mSource = r.readString(maxRecordIdLength);
                    spell.mName = r.readString(maxRecordIdLength);
                    spell.mFlags = r.read<std::uint32_t>();
                    spell.mEffects.resize(r.readCount(maxSpellEffects));
                    for (ActiveEffectState& effect : spell.mEffects)
                    {
                        effect.mEffectId = r.readString(maxRecordIdLength);
                        effect.mArg = r.readString(maxRecordIdLength);
                        effect.mMagnitude = r.read<float>();
                        effect.mDuration = r.read<float>();
                        effect.mTimeLeft = r.read<float>();
                        effect.mIndex = r.read<std::int32_t>();
                    }
                }
                result = std::move(m);
                break;
            }
            case Type::ActorEffect:
            {
                ActorEffect m;
                m.mAttach = r.read<std::uint8_t>();
                if (m.mAttach < 1 || m.mAttach > 2)
                    throw DecodeError("effect attachment out of range");
                m.mObject = readRefNum(r);
                m.mPlayerId = r.read<std::uint32_t>();
                m.mRemove = r.read<std::uint8_t>();
                m.mModel = r.readString(maxPathLength);
                m.mEffectId = r.readString(maxRecordIdLength);
                m.mBone = r.readString(maxRecordIdLength);
                m.mTexture = r.readString(maxPathLength);
                m.mLoop = r.read<std::uint8_t>();
                m.mAmbientLight = r.read<std::uint8_t>();
                result = std::move(m);
                break;
            }
            case Type::WorldEffect:
            {
                WorldEffect m;
                m.mModel = r.readString(maxPathLength);
                m.mTexture = r.readString(maxPathLength);
                m.mPosition = readVec3(r);
                m.mScale = r.read<float>();
                m.mMagic = r.read<std::uint8_t>();
                m.mAmbientLight = r.read<std::uint8_t>();
                result = std::move(m);
                break;
            }
            case Type::PlayerEquipment:
            {
                PlayerEquipment m;
                m.mPlayerId = r.read<std::uint32_t>();
                m.mItems.resize(r.readCount(maxEquipmentSlots));
                for (InventoryItem& item : m.mItems)
                {
                    item.mRecord = r.readString(maxRecordIdLength);
                    item.mCount = 1;
                    item.mSlot = r.read<std::int8_t>();
                }
                result = std::move(m);
                break;
            }
            case Type::ContainerContents:
            {
                ContainerContents m;
                m.mContainer = readRefNum(r);
                m.mLocked = r.read<std::uint8_t>();
                const std::size_t items = r.readCount(maxInventoryItems);
                m.mItems.resize(items);
                for (InventoryItem& item : m.mItems)
                {
                    item.mRecord = r.readString(maxRecordIdLength);
                    item.mCount = r.read<std::int32_t>();
                    readItemState(r, item);
                    if (item.mCount <= 0)
                        throw DecodeError("container item out of range");
                }
                result = std::move(m);
                break;
            }
            case Type::ObjectPlaced:
            {
                ObjectPlaced m;
                m.mRefNum = readRefNum(r);
                m.mRecord = r.readString(maxRecordIdLength);
                m.mCount = r.read<std::int32_t>();
                if (m.mCount <= 0)
                    throw DecodeError("placed count out of range");
                m.mPosition = readVec3(r);
                m.mYaw = r.read<float>();
                m.mRotX = r.read<float>();
                m.mRotY = r.read<float>();
                m.mScale = r.read<float>();
                if (!std::isfinite(m.mYaw) || !std::isfinite(m.mRotX) || !std::isfinite(m.mRotY))
                    throw DecodeError("placed rotation out of range");
                if (!std::isfinite(m.mScale) || m.mScale <= 0 || m.mScale > 100)
                    throw DecodeError("placed scale out of range");
                m.mCell = r.readString(maxCellIdLength);
                m.mYours = r.read<std::uint8_t>();
                m.mLocalObject = readRefNum(r);
                m.mCharge = r.read<std::int32_t>();
                m.mEnchantCharge = r.read<float>();
                m.mSoul = r.readString(maxRecordIdLength);
                result = std::move(m);
                break;
            }
            case Type::ObjectsRemoved:
            {
                ObjectsRemoved m;
                const std::size_t objects = r.readCount(maxRemovedObjects);
                m.mObjects.resize(objects);
                for (RefNum& refNum : m.mObjects)
                {
                    refNum.mIndex = r.read<std::uint32_t>();
                    refNum.mContentFile = r.read<std::int32_t>();
                }
                result = std::move(m);
                break;
            }
            case Type::ResetTimes:
            {
                ResetTimes m;
                m.mCells.resize(r.readCount(maxRemovedObjects));
                for (ResetTimes::Cell& cell : m.mCells)
                {
                    cell.mCell = r.readString(maxRecordIdLength);
                    cell.mSeconds = r.read<std::uint32_t>();
                }
                m.mObjects.resize(r.readCount(maxRemovedObjects));
                for (ResetTimes::Object& object : m.mObjects)
                {
                    object.mRefNum = readRefNum(r);
                    object.mSeconds = r.read<std::uint32_t>();
                }
                result = std::move(m);
                break;
            }
            case Type::JailSentence:
            {
                JailSentence m;
                m.mDays = r.read<std::uint16_t>();
                m.mSkills.resize(r.readCount(maxRemovedObjects));
                for (JailSentence::Skill& skill : m.mSkills)
                {
                    skill.mSkill = r.read<std::uint8_t>();
                    skill.mValue = r.read<std::int32_t>();
                    skill.mChange = r.read<std::int8_t>();
                }
                result = std::move(m);
                break;
            }
            case Type::ObjectsRestored:
            {
                ObjectsRestored m;
                const std::size_t objects = r.readCount(maxRemovedObjects);
                m.mObjects.resize(objects);
                for (RefNum& refNum : m.mObjects)
                {
                    refNum.mIndex = r.read<std::uint32_t>();
                    refNum.mContentFile = r.read<std::int32_t>();
                }
                result = std::move(m);
                break;
            }
            default:
                throw DecodeError("unknown server message");
        }
        r.expectEnd();
        return result;
    }
}
