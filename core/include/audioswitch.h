#pragma once

#ifdef __cplusplus
extern "C" {
#endif

/* UTF-8 input. Returns a versioned JSON object, or NULL on allocation failure.
   The caller owns the result and must release it with as_string_free. */
char *as_probe_media(const char *path_utf8);
void as_string_free(char *value);

#ifdef __cplusplus
}
#endif
