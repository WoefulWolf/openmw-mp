#include "serverconsole.hpp"

#include <sstream>

#include <components/compiler/exception.hpp>
#include <components/compiler/extensions.hpp>
#include <components/compiler/lineparser.hpp>
#include <components/compiler/locals.hpp>
#include <components/compiler/output.hpp>
#include <components/compiler/scanner.hpp>
#include <components/compiler/streamerrorhandler.hpp>
#include <components/debug/debuglog.hpp>
#include <components/interpreter/interpreter.hpp>

#include "../openmw/mwscript/compilercontext.hpp"
#include "../openmw/mwscript/extensions.hpp"
#include "../openmw/mwscript/interpretercontext.hpp"
#include "../openmw/mwworld/ptr.hpp"

namespace OMWServer
{
    bool runConsoleLine(const Compiler::Extensions& extensions, const std::string& line)
    {
        MWScript::CompilerContext context(MWScript::CompilerContext::Type_Console);
        context.setExtensions(&extensions);
        Compiler::StreamErrorHandler errors;
        Compiler::Locals locals;
        Compiler::Output output(locals);
        try
        {
            std::istringstream input(line + '\n');
            Compiler::Scanner scanner(errors, input, &extensions);
            Compiler::LineParser parser(errors, context, output.getLocals(), output.getLiterals(), output.getCode(), true);
            scanner.scan(parser);
        }
        catch (const Compiler::SourceException&)
        {
        }
        catch (const std::exception& e)
        {
            Log(Debug::Error) << "Console: " << line << ": " << e.what();
            return false;
        }
        if (!errors.isGood())
        {
            Log(Debug::Error) << "Console: " << line << " does not compile";
            return false;
        }
        try
        {
            MWScript::InterpreterContext interpreterContext(nullptr, MWWorld::Ptr());
            Interpreter::Interpreter interpreter;
            MWScript::installOpcodes(interpreter, false);
            interpreter.run(output.getProgram(), interpreterContext);
        }
        catch (const std::exception& e)
        {
            Log(Debug::Error) << "Console: " << line << ": " << e.what();
            return false;
        }
        return true;
    }
}
