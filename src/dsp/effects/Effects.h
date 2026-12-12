// The effect algorithms Nocturne ships (the processor's default factory).
#pragma once

#include <memory>

#include "BbdDelay.h"
#include "Chorus.h"
#include "DigitalDelay.h"
#include "EffectsChain.h"

namespace nocturne::dsp::fx
{
/** Types not implemented yet return nullptr (the chain passes them through). */
inline std::unique_ptr<Processor> makeEffect (Type t)
{
    switch (t)
    {
        case Type::bbd: return std::make_unique<BbdDelay>();
        case Type::ddl: return std::make_unique<DigitalDelay>();
        case Type::chorus: return std::make_unique<Chorus>();
        default: return nullptr;
    }
}
} // namespace nocturne::dsp::fx
