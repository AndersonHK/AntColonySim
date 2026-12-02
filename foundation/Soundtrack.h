#pragma once
#include "MidiMusic.h"
#include <map>
namespace antcolonysim {
class Resources;
class SoundEffects;
class Soundtrack {
  public:
    Soundtrack(const Resources &resources, const SoundEffects &effects);
    const MidiPcm &song(std::int16_t id);

  private:
    const Resources &resources_;
    MidiSampleBank instruments_;
    std::map<std::int16_t, MidiPcm> songs_;
};
} // namespace antcolonysim
