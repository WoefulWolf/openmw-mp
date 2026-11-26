#ifndef OPENMW_MP_REMOTEDIALOGUE_H
#define OPENMW_MP_REMOTEDIALOGUE_H

#include <functional>
#include <list>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <components/multiplayer/protocol/messages.hpp>

#include "../openmw/mwbase/dialoguemanager.hpp"
#include "../openmw/mwworld/ptr.hpp"

namespace OMWMp
{
    /// Dialogue manager for the vanilla dialogue window; the server runs the conversation
    class RemoteDialogueManager final : public MWBase::DialogueManager
    {
    public:
        using Send = std::function<void(const Multiplayer::Protocol::ClientMessage&)>;
        using ServerRef = std::function<Multiplayer::Protocol::RefNum(const MWWorld::Ptr&)>;

        RemoteDialogueManager(Send send, ServerRef serverRef);

        /// The window opens only if the server answers with a greeting
        void requestTalk(const MWWorld::Ptr& actor);

        void apply(const Multiplayer::Protocol::DialogueReply& reply);

        void clear() override;
        bool isInChoice() const override { return !mChoices.empty(); }
        bool startDialogue(const MWWorld::Ptr& actor, ResponseCallback* callback) override;
        void executeScript(const std::string& /*script*/, const MWWorld::Ptr& /*actor*/) override {}
        bool inJournal(const ESM::RefId& /*topicId*/, const ESM::RefId& /*infoId*/) const override { return false; }
        void addTopic(const ESM::RefId& /*topic*/) override {}
        void addChoice(std::string_view /*text*/, int /*choice*/) override {}
        const std::vector<std::pair<std::string, int>>& getChoices() const override { return mChoices; }
        bool isGoodbye() const override { return mGoodbye; }
        void goodbye() override { mGoodbye = true; }
        bool say(const MWWorld::Ptr& /*actor*/, const ESM::RefId& /*topic*/) override { return false; }
        void keywordSelected(std::string_view keyword, ResponseCallback* callback) override;
        void goodbyeSelected() override;
        void questionAnswered(int answer, ResponseCallback* callback) override;
        std::list<std::string> getAvailableTopics() override { return mTopics; }
        int getTopicFlag(const ESM::RefId& topic) const override;
        bool checkServiceRefused(ResponseCallback* callback, ServiceType service) override;
        void persuade(int type, ResponseCallback* callback) override;
        void applyBarterDispositionChange(int /*delta*/) override {}
        size_t countSavedGameRecords() const override { return 0; }
        void write(ESM::ESMWriter& /*writer*/, Loading::Listener& /*progress*/) const override {}
        void readRecord(ESM::ESMReader& /*reader*/, uint32_t /*type*/) override {}
        void modFactionReaction(const ESM::RefId&, const ESM::RefId&, int) override {}
        void setFactionReaction(const ESM::RefId&, const ESM::RefId&, int) override {}
        int getFactionReaction(const ESM::RefId&, const ESM::RefId&) const override { return 0; }
        const std::map<ESM::RefId, int>* getFactionReactionOverrides(const ESM::RefId&) const override
        {
            return nullptr;
        }
        void clearInfoActor(const MWWorld::Ptr& /*actor*/) const override {}

    private:
        void reset();

        Send mSend;
        ServerRef mServerRef;
        std::optional<ESM::RefNum> mRequested; // local ref, until the window opens
        std::optional<Multiplayer::Protocol::DialogueReply> mGreeting;
        bool mActive = false;
        Multiplayer::Protocol::RefNum mSpeaker;
        ResponseCallback* mCallback = nullptr; // the window's
        std::list<std::string> mTopics;
        std::map<ESM::RefId, int> mTopicFlags;
        std::vector<std::pair<std::string, int>> mChoices;
        bool mGoodbye = false;
    };
}

#endif
