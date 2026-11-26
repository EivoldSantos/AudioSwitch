#pragma once

#ifdef __cplusplus
extern "C" {
#endif

/* UTF-8 input. Returns a versioned JSON object, or NULL on allocation failure.
   The caller owns the result and must release it with as_string_free. */
char *as_probe_media(const char *path_utf8);
void as_string_free(char *value);

/* Temporal logic. All three take UTF-8 input and return a schemaVersion 1 JSON
   object that the caller releases with as_string_free. Errors never throw. */

/* Request: {schemaVersion, policy: "legacy"|"project", audio: {refStart, refEnd,
   foreignStart, foreignEnd}, minSegmentDuration, maxDurationDiffPercent,
   anchors: [{ref, foreign, origin: "visual"|"manual", refFrame?, foreignFrame?, score?}]}.
   Result: final anchors, rejected anchors with reason, segments and the legacy CSV rows. */
char *as_compute_segments(const char *request_json);

/* Request: {anchors: [...], refDuration?, foreignDuration?}. Result lists conflicts
   (out_of_media, zero_interval, non_monotonic, not_finite) with the anchor indices. */
char *as_validate_anchors(const char *request_json);

/* Parses "HH:MM:SS:MS>HH:MM:SS:MS,..." with the legacy grammar. Invalid entries are
   skipped and reported in "warnings". */
char *as_parse_force_points(const char *text_utf8);

/* Visual matching (blocking; run it off the UI thread). Request: {ref, foreign, sceneThreshold?
   (0.25), matchThreshold? (0.7), similarityThreshold? (4, negative disables), precise?, keepAspect?,
   uniformInterval? (0 = skip), uniformMatchThreshold?, cropCenter?, minVariance?, minLaplacian?,
   minEdgePixels?, audio?: {refStart, refEnd, foreignStart, foreignEnd} (required when uniformInterval > 0)}.
   Result: anchors [{ref, foreign, origin: "visual", refFrame, foreignFrame, score}] in the shape that
   as_compute_segments accepts, plus stats. Fails with code "no_anchors" (and stats) when no pair survives. */
char *as_find_anchors(const char *request_json);

/* Diagnostic: scene frames of one file. Request: {path, threshold?, keepAspect?, withDetail?}.
   Result: frames [{number, time, width, height, matchCrc32, hash?, pngSize?}] and the container duration.
   Used by the parity tests against the legacy frame extraction. */
char *as_scene_frames(const char *request_json);

/* Uniform sampling (blocking). Request: {ref, foreign, interval, audio:{refStart,refEnd,foreignStart,foreignEnd},
   anchors?: [{ref,foreign}], matchThreshold? (0.7), cropCenter? (0.7), minVariance? (150), minLaplacian? (40),
   minEdgePixels? (300)}. Result: anchors with UNIFORM_SAMPLE_* names plus stats. as_find_anchors also runs this
   stage when uniformInterval > 0 (audio required). */
char *as_uniform_samples(const char *request_json);

/* Diagnostic: one frame at -ss time, after scale+pad to 854x480. Request: {path, time, width?, height?}. */
char *as_grab_frame(const char *request_json);

#ifdef __cplusplus
}
#endif
