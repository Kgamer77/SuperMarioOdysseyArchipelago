#include "Scene/StageSceneStateFileSelect.hpp"

#include "Scene/StageSceneStateModConfig.hpp"

#include "Library/Base/StringUtil.h"
#include "al/Library/Controller/InputFunction.h"
#include "al/Library/Layout/LayoutActionFunction.h"
#include "al/Library/Layout/LayoutActorUtil.h"
#include "al/Library/Layout/LayoutInitInfo.h"
#include "al/Library/Nerve/NerveUtil.h"

#include "../audio/CustomBgmManager.h"
#include "Archipelago/Archipelago.h"
#include "EntranceDB.h"
#include "Multiplayer/MpDebugLog.h"
#include "Multiplayer/RoomSnapshot.h"
#include "Multiplayer/main.hpp"
#include "Multiplayer/server/Client.hpp"
#include "MusicDB.h"
#include "Randomizer/AbilityOverlay.h"
#include "Randomizer/AbilityRando.h"
#include "Randomizer/ArrivalLog.h"
#include "Randomizer/BingoBoard.h"
#include "Randomizer/CaptureRando.h"
#include "Randomizer/GlobalConfig.h"
#include "Randomizer/HintEconomy.h"
#include "Randomizer/KingdomProgress.h"
#include "Randomizer/LogicData.h"
#include "Randomizer/MenuText.h"
#include "Randomizer/MoonRando.h"
#include "Randomizer/MusicRando.h"
#include "Randomizer/Nuzlocke.h"
#include "Randomizer/PaintingRando.h"
#include "Randomizer/Presets.h"
#include "Randomizer/ProgressionHooks.h"
#include "Randomizer/Randomizer.h"
#include "Randomizer/RequirementRando.h"
#include "Randomizer/ScenarioPatcher.h"
#include "Randomizer/SeedGenerator.h"
#include "Randomizer/StartPositionRando.h"
#include "Randomizer/TrackerBridge.h"
#include "Randomizer/UserPresets.h"
#include "Randomizer/WorldMeta.h"
#include "SD/SDHooks.h"
#include "ShineDB.h"
#include "game/Layout/FooterParts.h"
#include "game/Layout/ShopLayoutInfo.h"
#include "game/MapObj/ChangeStageInfo.h"
#include "game/Scene/TitleMenuScene.h"
#include "game/System/GameDataFile.h"
#include "game/System/GameDataFunction.h"
#include "game/System/GameDataHolder.h"
#include "game/System/GameDataHolderWriter.h"
#include "game/System/SaveDataAccessFunction.h"
#include "game/Util/StageInputFunction.h"
#include "gfx/seadColor.h"

#include "nn/fs.h"
#include "nn/os.h"
#include "nn/time.h"
#include "nn/util.h"
#include <cstdarg>
#include <cstdlib>
#include <cstring>

void StageSceneStateFileSelect::exeOpenKeyboardArchipelagoHostName() {
    if (al::isFirstStep(this)) {
        if (mCurrentList)
            mCurrentList->deactivate();

        mKeyboard->setHeaderText(MenuText::DESC_ARCHIPELAGO_HOSTNAME_LABEL);
        // The system keyboard still highlights each key as it's pressed -
        // that's OS-level overlay behavior no KeyboardConfig flag can turn
        // off, so masking the result can't hide the keypresses themselves.
        //
        // Kept in sync with the identical string in StageSceneStateModConfig's
        // exeOpenKeyboardTrackerField - this is the second, separate call site
        // for the same "Tracker Room Code" keyboard (file-select wizard vs.
        // pause menu). The long Streamer Mode variant here is what actually
        // triggered the SetGuideText/AbortImpl crash (confirmed via
        // mp_debug.log: SetSubTextUtf8 len=162, the old string, on a build
        // where the pause-menu copy had already been shortened) - fixing only
        // the other copy earlier missed this one entirely.
        mKeyboard->setSubText(Randomizer::isStreamerModeEnabled()
                ? MenuText::KEYBOARD_TRACKER_ROOM_CODE_STREAMER_SUBTEXT
                : MenuText::KEYBOARD_TRACKER_ROOM_CODE_SUBTEXT);

        mKeyboard->openKeyboard(Archipelago::getHost(), [](nn::swkbd::KeyboardConfig& config) {
            config.keyboardMode = nn::swkbd::KeyboardMode::ModeASCII;
            config.textMaxLength = Archipelago::kArchipelagoNameSize;
            config.textMinLength = 1;
            config.isUseUtf8 = true;
            config.inputFormMode = nn::swkbd::InputFormMode::OneLine;
            config.passwordMode = nn::swkbd::PasswordMode::Show;
        });

        while (!mKeyboard->isDone())
            nn::os::YieldThread();

        if (!mKeyboard->isCancelled())
            Archipelago::setHostName(mKeyboard->getResult());

        refreshPage();
        al::setNerve(this, &NrvStageSceneStateFileSelect.NewSaveSettings);
    }
}

void StageSceneStateFileSelect::exeOpenKeyboardArchipelagoPort() {
    if (al::isFirstStep(this)) {
        if (mCurrentList)
            mCurrentList->deactivate();

        mKeyboard->setHeaderText(MenuText::DESC_ARCHIPELAGO_PORT_LABEL);
        // The system keyboard still highlights each key as it's pressed -
        // that's OS-level overlay behavior no KeyboardConfig flag can turn
        // off, so masking the result can't hide the keypresses themselves.
        //
        // Kept in sync with the identical string in StageSceneStateModConfig's
        // exeOpenKeyboardTrackerField - this is the second, separate call site
        // for the same "Tracker Room Code" keyboard (file-select wizard vs.
        // pause menu). The long Streamer Mode variant here is what actually
        // triggered the SetGuideText/AbortImpl crash (confirmed via
        // mp_debug.log: SetSubTextUtf8 len=162, the old string, on a build
        // where the pause-menu copy had already been shortened) - fixing only
        // the other copy earlier missed this one entirely.
        mKeyboard->setSubText(Randomizer::isStreamerModeEnabled()
                ? MenuText::KEYBOARD_TRACKER_ROOM_CODE_STREAMER_SUBTEXT
                : MenuText::KEYBOARD_TRACKER_ROOM_CODE_SUBTEXT);

        mKeyboard->openKeyboard(std::to_string(Archipelago::getPort()).c_str(), [](nn::swkbd::KeyboardConfig& config) {
            config.keyboardMode = nn::swkbd::KeyboardMode::ModeNumeric;
            config.textMaxLength = Archipelago::kArchipelagoMaxPortDigits;
            config.textMinLength = 1;
            config.isUseUtf8 = true;
            config.inputFormMode = nn::swkbd::InputFormMode::OneLine;
        });

        while (!mKeyboard->isDone())
            nn::os::YieldThread();

        if (!mKeyboard->isCancelled())
            Archipelago::setPort(atoi(mKeyboard->getResult()));

        refreshPage();
        al::setNerve(this, &NrvStageSceneStateFileSelect.NewSaveSettings);
    }
}

void StageSceneStateFileSelect::exeOpenKeyboardArchipelagoSlotName() {
    if (al::isFirstStep(this)) {
        if (mCurrentList)
            mCurrentList->deactivate();

        mKeyboard->setHeaderText(MenuText::DESC_ARCHIPELAGO_SLOT_LABEL);
        // The system keyboard still highlights each key as it's pressed -
        // that's OS-level overlay behavior no KeyboardConfig flag can turn
        // off, so masking the result can't hide the keypresses themselves.
        //
        // Kept in sync with the identical string in StageSceneStateModConfig's
        // exeOpenKeyboardTrackerField - this is the second, separate call site
        // for the same "Tracker Room Code" keyboard (file-select wizard vs.
        // pause menu). The long Streamer Mode variant here is what actually
        // triggered the SetGuideText/AbortImpl crash (confirmed via
        // mp_debug.log: SetSubTextUtf8 len=162, the old string, on a build
        // where the pause-menu copy had already been shortened) - fixing only
        // the other copy earlier missed this one entirely.
        mKeyboard->setSubText(Randomizer::isStreamerModeEnabled()
                ? MenuText::KEYBOARD_TRACKER_ROOM_CODE_STREAMER_SUBTEXT
                : MenuText::KEYBOARD_TRACKER_ROOM_CODE_SUBTEXT);

        mKeyboard->openKeyboard(Archipelago::getSlot(), [](nn::swkbd::KeyboardConfig& config) {
            config.keyboardMode = nn::swkbd::KeyboardMode::ModeASCII;
            config.textMaxLength = Archipelago::kArchipelagoNameSize;
            config.textMinLength = 1;
            config.isUseUtf8 = true;
            config.inputFormMode = nn::swkbd::InputFormMode::OneLine;
            config.passwordMode = nn::swkbd::PasswordMode::Show;
        });

        while (!mKeyboard->isDone())
            nn::os::YieldThread();

        if (!mKeyboard->isCancelled())
            Archipelago::setSlot(mKeyboard->getResult());

        refreshPage();
        al::setNerve(this, &NrvStageSceneStateFileSelect.NewSaveSettings);
    }
}

void StageSceneStateFileSelect::exeOpenKeyboardArchipelagoPassword() {
    if (al::isFirstStep(this)) {
        if (mCurrentList)
            mCurrentList->deactivate();

        mKeyboard->setHeaderText(MenuText::DESC_ARCHIPELAGO_PASSWORD_LABEL);
        // The system keyboard still highlights each key as it's pressed -
        // that's OS-level overlay behavior no KeyboardConfig flag can turn
        // off, so masking the result can't hide the keypresses themselves.
        //
        // Kept in sync with the identical string in StageSceneStateModConfig's
        // exeOpenKeyboardTrackerField - this is the second, separate call site
        // for the same "Tracker Room Code" keyboard (file-select wizard vs.
        // pause menu). The long Streamer Mode variant here is what actually
        // triggered the SetGuideText/AbortImpl crash (confirmed via
        // mp_debug.log: SetSubTextUtf8 len=162, the old string, on a build
        // where the pause-menu copy had already been shortened) - fixing only
        // the other copy earlier missed this one entirely.
        mKeyboard->setSubText(Randomizer::isStreamerModeEnabled()
                ? MenuText::KEYBOARD_TRACKER_ROOM_CODE_STREAMER_SUBTEXT
                : MenuText::KEYBOARD_TRACKER_ROOM_CODE_SUBTEXT);

        mKeyboard->openKeyboard(Archipelago::getPassword(), [](nn::swkbd::KeyboardConfig& config) {
            config.keyboardMode = nn::swkbd::KeyboardMode::ModeASCII;
            config.textMaxLength = Archipelago::kArchipelagoNameSize;
            config.textMinLength = 0;
            config.isUseUtf8 = true;
            config.inputFormMode = nn::swkbd::InputFormMode::OneLine;
            config.passwordMode = nn::swkbd::PasswordMode::Hide;
        });

        while (!mKeyboard->isDone())
            nn::os::YieldThread();

        if (!mKeyboard->isCancelled())
            Archipelago::setPassword(mKeyboard->getResult());

        refreshPage();
        al::setNerve(this, &NrvStageSceneStateFileSelect.NewSaveSettings);
    }
}

void StageSceneStateFileSelect::exeArchipelagoConnect() {
}