#include "ref.hpp"

#include <components/interpreter/runtime.hpp>

#include "../mwbase/environment.hpp"
#include "../mwbase/world.hpp"

#include "interpretercontext.hpp"

MWWorld::Ptr MWScript::ExplicitRef::operator()(Interpreter::Runtime& runtime, bool required, bool activeOnly) const
{
    ESM::RefId id = ESM::RefId::stringRefId(runtime.getStringLiteral(runtime[0].mInteger));
    runtime.pop();

    MWWorld::Ptr ptr = required ? MWBase::Environment::get().getWorld()->getPtr(id, activeOnly)
                                : MWBase::Environment::get().getWorld()->searchPtr(id, activeOnly);
    // A phase's own copy, if it has one
    if (const PhaseHook* phase = getPhaseHook(); phase && !ptr.isEmpty())
        ptr = phase->resolve(ptr);
    return ptr;
}

MWWorld::Ptr MWScript::ImplicitRef::operator()(Interpreter::Runtime& runtime, bool required, bool activeOnly) const
{
    MWScript::InterpreterContext& context = static_cast<MWScript::InterpreterContext&>(runtime.getContext());

    return context.getReference(required);
}
