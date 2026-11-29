#include "remotedialogue.hpp"

#include <components/debug/debuglog.hpp>

#include "../openmw/mwbase/environment.hpp"
#include "../openmw/mwbase/windowmanager.hpp"
#include "../openmw/mwgui/dialogue.hpp"
#include "../openmw/mwgui/mode.hpp"
#include "../openmw/mwbase/world.hpp"
#include "../openmw/mwmechanics/npcstats.hpp"
#include "../openmw/mwworld/class.hpp"
#include "../openmw/mwworld/cellref.hpp"
#include "../openmw/mwworld/worldmodel.hpp"

namespace OMWMp
{
    namespace Protocol = Multiplayer::Protocol;

    RemoteDialogueManager::RemoteDialogueManager(Send send, ServerRef serverRef)
        : mSend(std::move(send))
        , mServerRef(std::move(serverRef))
    {
    }

    void RemoteDialogueManager::reset()
    {
        mActive = false;
        mCallback = nullptr;
        mTopics.clear();
        mTopicFlags.clear();
        mChoices.clear();
        mGoodbye = false;
    }

    void RemoteDialogueManager::clear()
    {
        reset();
    }

    void RemoteDialogueManager::requestTalk(const MWWorld::Ptr& actor)
    {
        reset();
        mGreeting.reset();
        mSpeaker = mServerRef(actor);
        mRequested = actor.getCellRef().getRefNum();
        mSend(Protocol::Talk{ mSpeaker });
    }

    bool RemoteDialogueManager::startDialogue(const MWWorld::Ptr& actor, ResponseCallback* callback)
    {
        if (mGreeting && mServerRef(actor).mIndex == mSpeaker.mIndex
            && mServerRef(actor).mContentFile == mSpeaker.mContentFile)
        {
            // Opened by requestTalk
            const Protocol::DialogueReply greeting = std::move(*mGreeting);
            mGreeting.reset();
            mActive = true;
            mCallback = callback;
            apply(greeting);
            return true;
        }
        reset();
        mSpeaker = mServerRef(actor);
        mActive = true;
        mCallback = callback;
        mSend(Protocol::Talk{ mSpeaker });
        return true; // greeting follows from the server
    }

    void RemoteDialogueManager::keywordSelected(std::string_view keyword, ResponseCallback* callback)
    {
        if (!mActive)
            return;
        mCallback = callback;
        Protocol::DialogueAction action;
        action.mKind = Protocol::DialogueAction::sTopic;
        action.mTopic = std::string(keyword);
        mSend(action);
    }

    void RemoteDialogueManager::questionAnswered(int answer, ResponseCallback* callback)
    {
        if (!mActive)
            return;
        mCallback = callback;
        Protocol::DialogueAction action;
        action.mKind = Protocol::DialogueAction::sChoice;
        action.mChoice = answer;
        mSend(action);
    }

    void RemoteDialogueManager::goodbyeSelected()
    {
        if (!mActive)
            return;
        Protocol::DialogueAction action;
        action.mKind = Protocol::DialogueAction::sGoodbye;
        mSend(action);
        reset(); // the window closes itself
    }

    int RemoteDialogueManager::getTopicFlag(const ESM::RefId& topic) const
    {
        const auto found = mTopicFlags.find(topic);
        return found == mTopicFlags.end() ? 0 : found->second;
    }

    bool RemoteDialogueManager::checkServiceRefused(ResponseCallback* callback, ServiceType service)
    {
        // The server decides: a refusal comes as an answer, a service as its window opening. The window's first,
        // general check (Any) passes, so it goes on to ask for the service picked.
        if (service == Any)
            return false;
        if (!mActive)
            return true;
        mCallback = callback;
        Protocol::DialogueAction action;
        action.mKind = Protocol::DialogueAction::sService;
        action.mChoice = static_cast<std::int32_t>(service);
        mSend(action);
        return true;
    }

    void RemoteDialogueManager::persuade(int type, ResponseCallback* callback)
    {
        // The server rolls it, pays a bribe and moves the disposition; its answer comes as the reply
        if (!mActive)
            return;
        mCallback = callback;
        Protocol::DialogueAction action;
        action.mKind = Protocol::DialogueAction::sPersuade;
        action.mChoice = type;
        mSend(action);
    }

    void RemoteDialogueManager::apply(const Protocol::DialogueReply& reply)
    {
        MWBase::WindowManager& windows = *MWBase::Environment::get().getWindowManager();
        if (reply.mStatus == Protocol::DialogueReply::sForced)
        {
            // Forced greeting, e.g. a guard arrest; replaces any open conversation
            const MWWorld::Ptr actor = MWBase::Environment::get().getWorldModel()->getPtr(
                ESM::RefNum{ reply.mActor.mIndex, reply.mActor.mContentFile });
            if (actor.isEmpty())
                return;
            if (mActive)
                windows.removeGuiMode(MWGui::GM_Dialogue);
            reset();
            mSpeaker = reply.mActor;
            mGreeting = reply;
            mGreeting->mStatus = Protocol::DialogueReply::sStarted;
            windows.pushGuiMode(MWGui::GM_Dialogue, actor);
            return;
        }
        if (reply.mActor.mIndex != mSpeaker.mIndex || reply.mActor.mContentFile != mSpeaker.mContentFile)
            return; // a conversation we already left
        // The server's disposition and gold for this character, so the bar and the prices match it
        if (const MWWorld::Ptr actor = MWBase::Environment::get().getWorldModel()->getPtr(
                ESM::RefNum{ reply.mActor.mIndex, reply.mActor.mContentFile });
            !actor.isEmpty() && actor.getClass().isActor())
        {
            MWMechanics::CreatureStats& stats = actor.getClass().getCreatureStats(actor);
            stats.setGoldPool(reply.mGold);
            stats.setLastRestockTime(MWBase::Environment::get().getWorld()->getTimeStamp());
            if (actor.getClass().isNpc())
            {
                MWMechanics::NpcStats& npc = actor.getClass().getNpcStats(actor);
                npc.setBaseDisposition(reply.mDisposition);
                npc.setCrimeDispositionModifier(reply.mCrimeDisposition);
                npc.setCrimeId(-1);
            }
        }
        if (!mActive && mRequested)
        {
            // Only a greeting opens the window
            const ESM::RefNum requested = *mRequested;
            mRequested.reset();
            if (reply.mStatus != Protocol::DialogueReply::sStarted)
            {
                for (const Protocol::DialogueReply::Response& response : reply.mResponses)
                    windows.messageBox(response.mText);
                reset();
                return;
            }
            const MWWorld::Ptr actor = MWBase::Environment::get().getWorldModel()->getPtr(requested);
            if (actor.isEmpty())
                return;
            mGreeting = reply;
            windows.pushGuiMode(MWGui::GM_Dialogue, actor);
            return;
        }
        if (!mActive)
            return;
        if (reply.mStatus == Protocol::DialogueReply::sRefused || reply.mStatus == Protocol::DialogueReply::sEnded)
        {
            for (const Protocol::DialogueReply::Response& response : reply.mResponses)
                windows.messageBox(response.mText);
            reset();
            windows.removeGuiMode(MWGui::GM_Dialogue);
            return;
        }
        mTopics.clear();
        mTopicFlags.clear();
        for (const Protocol::DialogueReply::Topic& topic : reply.mTopics)
        {
            mTopics.push_back(topic.mName);
            mTopicFlags[ESM::RefId::stringRefId(topic.mName)] = topic.mFlags;
        }
        mChoices.clear();
        for (const auto& [text, id] : reply.mChoices)
            mChoices.emplace_back(text, id);
        mGoodbye = reply.mGoodbye != 0;
        if (mCallback)
        {
            for (const Protocol::DialogueReply::Response& response : reply.mResponses)
                mCallback->addResponse(response.mTitle, response.mText);
            // The window read its topics before this reply came
            if (const auto* window = dynamic_cast<MWGui::ResponseCallback*>(mCallback))
                window->updateTopics();
        }
    }
}
