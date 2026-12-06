#include "drumbox_sound.h"

#include <circle/timer.h>

#include "synth.h"

DrumboxSound::DrumboxSound(CInterruptSystem* interrupt, Synth* synth)
    : CI2SSoundBaseDevice(interrupt, kSampleRate, kChunkWords, TRUE /* slave */),
      synth_(synth) {}

unsigned DrumboxSound::GetChunk(u32* buffer, unsigned chunkSize) {
    if (chunkSize > kChunkWords) chunkSize = kChunkWords;
    const u64 start = CTimer::GetClockTicks64();
    synth_->process(scratch_, static_cast<int>(chunkSize / 2), 2, static_cast<u32>(start));
    const u64 used = CTimer::GetClockTicks64() - start;
    synth_->reportLoad(static_cast<float>(used) / CLOCKHZ,
                       static_cast<float>(chunkSize / 2) / kSampleRate);

    const int max = GetRangeMax();  // 24-bit samples in 32-bit words
    for (unsigned i = 0; i < chunkSize; ++i) {
        buffer[i] = static_cast<u32>(static_cast<int>(scratch_[i] * max));
    }
    return chunkSize;
}
