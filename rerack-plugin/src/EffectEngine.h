#pragma once

#include "EffectCatalog.h"

class IEngine
{
public:
    virtual ~IEngine() = default;
    virtual void prepare (const EngineContext&, const int* values, double beatMs) = 0;
    virtual void reset() noexcept = 0;
    virtual void update (const int* values, double beatMs) = 0;
    virtual bool hasUpdate (const int* values, double beatMs) const = 0;
    // The destination is preallocated by the same effect factory.
    virtual void snapshotTo (IEngine& shadow) const = 0;
    virtual void process (const float* inL, const float* inR, float* outL, float* outR, int frames,
                          rr_input_mode monoMode = RR_MODE_NONE) = 0;
    virtual void align (double position) = 0;
    virtual bool isValid() const = 0;
};
