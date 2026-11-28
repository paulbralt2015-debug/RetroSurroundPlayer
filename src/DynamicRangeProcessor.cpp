#include "DynamicRangeProcessor.h"

// Implementation is header-only so the same compressor can be used by
// each decoded PCM channel without allocations in the audio callback.
