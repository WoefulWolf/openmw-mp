#include "joinwindow.hpp"

#include <MyGUI_Button.h>
#include <MyGUI_EditBox.h>
#include <MyGUI_ListBox.h>
#include <MyGUI_TextBox.h>

#include <components/misc/strings/algorithm.hpp>

#include "../openmw/mwbase/environment.hpp"
#include "../openmw/mwbase/windowmanager.hpp"
#include "../openmw/mwgui/confirmationdialog.hpp"

namespace OMWMp
{
    namespace
    {
        std::string trimmed(const std::string& text)
        {
            const std::size_t first = text.find_first_not_of(" \t");
            if (first == std::string::npos)
                return {};
            return text.substr(first, text.find_last_not_of(" \t") - first + 1);
        }
    }

    JoinWindow::JoinWindow(Callbacks callbacks, const std::string& server, const std::string& account)
        : WindowModal("openmw_mp_join.layout")
        , mCallbacks(std::move(callbacks))
    {
        getWidget(mLoginPanel, "LoginPanel");
        getWidget(mCharacterPanel, "CharacterPanel");
        getWidget(mServerEdit, "ServerEdit");
        getWidget(mAccountEdit, "AccountEdit");
        getWidget(mPasswordEdit, "PasswordEdit");
        getWidget(mLoginStatus, "LoginStatus");
        getWidget(mConnectButton, "ConnectButton");
        getWidget(mCancelButton, "CancelButton");
        getWidget(mCharactersTitle, "CharactersTitle");
        getWidget(mCharacterList, "CharacterList");
        getWidget(mNameEdit, "NameEdit");
        getWidget(mCharacterStatus, "CharacterStatus");
        getWidget(mDeleteButton, "DeleteButton");
        getWidget(mBackButton, "BackButton");
        getWidget(mPlayButton, "PlayButton");

        mServerEdit->setCaption(server);
        mAccountEdit->setCaption(account);

        mConnectButton->eventMouseButtonClick += MyGUI::newDelegate(this, &JoinWindow::onConnect);
        mCancelButton->eventMouseButtonClick += MyGUI::newDelegate(this, &JoinWindow::onCancel);
        mPlayButton->eventMouseButtonClick += MyGUI::newDelegate(this, &JoinWindow::onPlay);
        mDeleteButton->eventMouseButtonClick += MyGUI::newDelegate(this, &JoinWindow::onDelete);
        mBackButton->eventMouseButtonClick += MyGUI::newDelegate(this, &JoinWindow::onBack);
        for (MyGUI::EditBox* edit : { mServerEdit, mAccountEdit, mPasswordEdit })
            edit->eventEditSelectAccept += MyGUI::newDelegate(this, &JoinWindow::onLoginAccept);
        mNameEdit->eventEditSelectAccept += MyGUI::newDelegate(this, &JoinWindow::onNameAccept);
        mNameEdit->eventEditTextChange += MyGUI::newDelegate(this, &JoinWindow::onNameChanged);
        mCharacterList->eventListChangePosition += MyGUI::newDelegate(this, &JoinWindow::onCharacterSelected);
        mCharacterList->eventListSelectAccept += MyGUI::newDelegate(this, &JoinWindow::onCharacterActivated);

        showLogin({});
    }

    void JoinWindow::onOpen()
    {
        WindowModal::onOpen();
        center();
        MWBase::WindowManager& windows = *MWBase::Environment::get().getWindowManager();
        if (mLoginPanel->getVisible())
        {
            MyGUI::EditBox* focus = mServerEdit->getCaption().empty() ? mServerEdit
                : mAccountEdit->getCaption().empty()                 ? mAccountEdit
                                                                     : mPasswordEdit;
            windows.setKeyFocusWidget(focus);
        }
        else
            windows.setKeyFocusWidget(mCharacterList);
    }

    bool JoinWindow::exit()
    {
        if (mCallbacks.mCancel)
            mCallbacks.mCancel();
        return true;
    }

    void JoinWindow::showLogin(const std::string& status)
    {
        mBusy = false;
        enableButtons(true);
        mCharacterPanel->setVisible(false);
        mLoginPanel->setVisible(true);
        mLoginStatus->setCaption(status);
        mPasswordEdit->setCaption({});
        if (isVisible())
            MWBase::Environment::get().getWindowManager()->setKeyFocusWidget(
                mServerEdit->getCaption().empty() ? mServerEdit : mPasswordEdit);
    }

    void JoinWindow::showCharacters(
        const std::string& account, const std::vector<std::string>& characters, const std::string& status)
    {
        mBusy = false;
        enableButtons(true);
        mLoginPanel->setVisible(false);
        mCharacterPanel->setVisible(true);
        mCharactersTitle->setCaption("Characters of " + account);
        const std::string selected = mCharacterList->getIndexSelected() == MyGUI::ITEM_NONE
            ? std::string()
            : std::string(mCharacterList->getItemNameAt(mCharacterList->getIndexSelected()));
        mCharacterList->removeAllItems();
        for (const std::string& character : characters)
        {
            mCharacterList->addItem(character);
            if (Misc::StringUtils::ciEqual(character, selected))
                mCharacterList->setIndexSelected(mCharacterList->getItemCount() - 1);
        }
        if (mCharacterList->getIndexSelected() == MyGUI::ITEM_NONE && !characters.empty())
            mCharacterList->setIndexSelected(0);
        mCharacterStatus->setCaption(
            status.empty() && characters.empty() ? "No characters yet: type a name for a new one." : status);
        onNameChanged(mNameEdit);
        MWBase::Environment::get().getWindowManager()->setKeyFocusWidget(
            characters.empty() ? static_cast<MyGUI::Widget*>(mNameEdit) : mCharacterList);
    }

    void JoinWindow::setBusy(const std::string& status)
    {
        mBusy = true;
        enableButtons(false);
        (mLoginPanel->getVisible() ? mLoginStatus : mCharacterStatus)->setCaption(status);
    }

    void JoinWindow::enableButtons(bool enabled)
    {
        for (MyGUI::Button* button : { mConnectButton, mPlayButton, mDeleteButton, mBackButton })
            button->setEnabled(enabled);
    }

    std::string JoinWindow::chosen() const
    {
        const std::string typed = trimmed(mNameEdit->getCaption());
        if (!typed.empty())
            return typed;
        const size_t index = mCharacterList->getIndexSelected();
        return index == MyGUI::ITEM_NONE ? std::string() : std::string(mCharacterList->getItemNameAt(index));
    }

    void JoinWindow::onConnect(MyGUI::Widget*)
    {
        if (mBusy)
            return;
        const std::string server = trimmed(mServerEdit->getCaption());
        const std::string account = trimmed(mAccountEdit->getCaption());
        const std::string password = mPasswordEdit->getCaption();
        if (server.empty() || account.empty() || password.empty())
        {
            mLoginStatus->setCaption("Give the server, your account and its password.");
            return;
        }
        mCallbacks.mConnect(server, account, password);
    }

    void JoinWindow::onLoginAccept(MyGUI::EditBox* sender)
    {
        // Enter moves on to the next empty field, then connects
        for (MyGUI::EditBox* edit : { mServerEdit, mAccountEdit, mPasswordEdit })
        {
            if (edit != sender && edit->getCaption().empty())
            {
                MWBase::Environment::get().getWindowManager()->setKeyFocusWidget(edit);
                return;
            }
        }
        onConnect(sender);
    }

    void JoinWindow::onCancel(MyGUI::Widget*)
    {
        setVisible(false);
        exit();
    }

    void JoinWindow::onBack(MyGUI::Widget*)
    {
        if (mCallbacks.mCancel)
            mCallbacks.mCancel();
        showLogin({});
    }

    void JoinWindow::onPlay(MyGUI::Widget*)
    {
        if (mBusy)
            return;
        const std::string character = chosen();
        if (character.empty())
        {
            mCharacterStatus->setCaption("Pick a character, or type a name for a new one.");
            return;
        }
        mCallbacks.mPlay(character);
    }

    void JoinWindow::onNameAccept(MyGUI::EditBox* sender)
    {
        onPlay(sender);
    }

    void JoinWindow::onCharacterSelected(MyGUI::ListBox*, size_t index)
    {
        if (index != MyGUI::ITEM_NONE)
            mNameEdit->setCaption({});
        onNameChanged(mNameEdit);
    }

    void JoinWindow::onCharacterActivated(MyGUI::ListBox*, size_t index)
    {
        if (index == MyGUI::ITEM_NONE)
            return;
        mNameEdit->setCaption({});
        onPlay(mCharacterList);
    }

    void JoinWindow::onNameChanged(MyGUI::EditBox*)
    {
        // A typed name is a new character; only a picked one can be deleted
        const bool typing = !trimmed(mNameEdit->getCaption()).empty();
        if (typing && mCharacterList->getIndexSelected() != MyGUI::ITEM_NONE)
            mCharacterList->clearIndexSelected();
        mDeleteButton->setEnabled(!mBusy && !typing && mCharacterList->getIndexSelected() != MyGUI::ITEM_NONE);
        mPlayButton->setCaption(typing ? "Create" : "Play");
    }

    void JoinWindow::onDelete(MyGUI::Widget*)
    {
        const size_t index = mCharacterList->getIndexSelected();
        if (mBusy || index == MyGUI::ITEM_NONE)
            return;
        mDeleting = std::string(mCharacterList->getItemNameAt(index));
        MWGui::ConfirmationDialog* dialog = MWBase::Environment::get().getWindowManager()->getConfirmationDialog();
        dialog->askForConfirmation("Delete " + mDeleting + " for good? This cannot be undone.");
        dialog->eventOkClicked.clear();
        dialog->eventOkClicked += MyGUI::newDelegate(this, &JoinWindow::onDeleteConfirmed);
        dialog->eventCancelClicked.clear();
    }

    void JoinWindow::onDeleteConfirmed()
    {
        if (!mDeleting.empty())
            mCallbacks.mDelete(mDeleting);
        mDeleting.clear();
    }
}
