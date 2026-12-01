#include "sharedscripts.hpp"

#include <algorithm>
#include <array>
#include <string_view>

#include <components/compiler/opcodes.hpp>
#include <components/interpreter/program.hpp>
#include <components/misc/strings/algorithm.hpp>

namespace OMWServer
{
    namespace
    {
        // Implicit (own object) forms only
        constexpr std::array sharedExtensions{
            Compiler::Animation::opcodeSkipAnim,
            Compiler::Animation::opcodePlayAnim,
            Compiler::Animation::opcodeLoopAnim,
            Compiler::Cell::opcodeCellChanged,
            Compiler::Cell::opcodeGetWaterLevel,
            Compiler::Misc::opcodeDontSaveObject,
            Compiler::Misc::opcodeGetEffect,
            Compiler::Misc::opcodeGetCurrentTime,
            Compiler::Misc::opcodeGetSquareRoot,
            Compiler::Misc::opcodeMenuMode,
            Compiler::Misc::opcodeRandom,
            Compiler::Misc::opcodeGetSecondsPassed,
            Compiler::Sky::opcodeGetCurrentWeather,
            Compiler::Sound::opcodePlaySound3D,
            Compiler::Sound::opcodePlaySound3DVP,
            Compiler::Sound::opcodePlayLoopSound3D,
            Compiler::Sound::opcodePlayLoopSound3DVP,
            Compiler::Sound::opcodeStopSound,
            Compiler::Sound::opcodeGetSoundPlaying,
            Compiler::Stats::opcodeGetRace,
            Compiler::Transformation::opcodeSetAngle,
            Compiler::Transformation::opcodeSetAtStart,
            Compiler::Transformation::opcodeGetScale,
            Compiler::Transformation::opcodeGetAngle,
            Compiler::Transformation::opcodeGetPos,
            Compiler::Transformation::opcodeGetStartingPos,
            Compiler::Transformation::opcodeGetStartingAngle,
            Compiler::Transformation::opcodeRotate,
            Compiler::Transformation::opcodeRotateWorld,
            Compiler::Transformation::opcodeMove,
            Compiler::Transformation::opcodeMoveWorld,
        };

        // Shared by every story (see story.cpp)
        constexpr std::array<std::string_view, 6> calendar{ "gamehour", "dayspassed", "day", "month", "year",
            "timescale" };

        // The interpreter's own codes in segment 5: conversions, locals, arithmetic, comparisons, jumps, return
        constexpr unsigned int lastBasicCode = 37;
        constexpr unsigned int fetchGlobalShort = 42;
        constexpr unsigned int fetchGlobalFloat = 44;
    }

    bool runsOnceForAll(const Interpreter::Program& program)
    {
        const std::vector<Interpreter::Type_Code>& code = program.mInstructions;
        // The string literal pushed just before an instruction, if one was
        const auto pushedString = [&](std::size_t i) -> std::string_view {
            if (i == 0 || (code[i - 1] >> 24) != 0)
                return {};
            const unsigned int index = code[i - 1] & 0xffffff;
            return index < program.mStrings.size() ? std::string_view(program.mStrings[index]) : std::string_view();
        };
        for (std::size_t i = 0; i < code.size(); ++i)
        {
            const Interpreter::Type_Code instruction = code[i];
            switch (instruction >> 30)
            {
                case 0:
                    if ((instruction >> 24) > 2) // push, jump forward, jump back
                        return false;
                    continue;
                case 2:
                    return false;
            }
            switch (instruction >> 26)
            {
                case 0x30:
                {
                    const int opcode = (instruction >> 8) & 0x3ffff;
                    if (std::find(sharedExtensions.begin(), sharedExtensions.end(), opcode) == sharedExtensions.end())
                        return false; // message boxes too
                    continue;
                }
                case 0x32:
                {
                    const unsigned int opcode = instruction & 0x3ffffff;
                    if (opcode <= lastBasicCode)
                        continue;
                    if (opcode >= fetchGlobalShort && opcode <= fetchGlobalFloat)
                    {
                        const std::string_view name = pushedString(i);
                        if (std::none_of(calendar.begin(), calendar.end(),
                                [&](std::string_view day) { return Misc::StringUtils::ciEqual(day, name); }))
                            return false;
                        continue;
                    }
                    // How far the player is, or whether it is in sight: the nearest character's
                    if (static_cast<int>(opcode) == Compiler::Transformation::opcodeGetDistance
                        || static_cast<int>(opcode) == Compiler::Ai::opcodeGetLineOfSight)
                    {
                        if (!Misc::StringUtils::ciEqual(pushedString(i), "player"))
                            return false;
                        continue;
                    }
                    if (std::find(sharedExtensions.begin(), sharedExtensions.end(), static_cast<int>(opcode))
                        == sharedExtensions.end())
                        return false;
                    continue;
                }
            }
            return false;
        }
        return true;
    }
}
