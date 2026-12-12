// The effect algorithms Nocturne ships (the processor's default factory).
#pragma once

#include <memory>

#include "BbdDelay.h"
#include "Chorus.h"
#include "Flanger.h"
#include "Phaser.h"
#include "Reverb.h"
#include "SpringReverb.h"
#include "RingModulator.h"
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
        case Type::phaser1: return std::make_unique<Phaser> (PhaserModel::ph1);
        case Type::phaser2: return std::make_unique<Phaser> (PhaserModel::ph2);
        case Type::phaser3: return std::make_unique<Phaser> (PhaserModel::ph3);
        case Type::ringMod: return std::make_unique<RingModulator>();
        case Type::flanger1: return std::make_unique<Flanger> (FlangerModel::fl1);
        case Type::flanger2: return std::make_unique<Flanger> (FlangerModel::fl2);
        case Type::hall: return std::make_unique<FdnReverb> (ReverbModel::hall);
        case Type::room: return std::make_unique<FdnReverb> (ReverbModel::room);
        case Type::plate: return std::make_unique<FdnReverb> (ReverbModel::plate);
        case Type::spring: return std::make_unique<SpringReverb>();
        default: return nullptr;
    }
}
} // namespace nocturne::dsp::fx
