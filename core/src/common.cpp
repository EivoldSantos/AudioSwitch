#include "audioswitch.h"

#include <cstdlib>

extern "C" void as_string_free(char *value) {
    std::free(value);
}
