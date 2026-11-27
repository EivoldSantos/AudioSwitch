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

/* Phase 3: tracks. All three take UTF-8 JSON and return a schemaVersion 1 envelope. */

/* Remap SRT/ASS (or bitmap passthrough). Request: {path|text, format?: "srt"|"ass"|"bitmap",
   codec?, anchors: [{ref,foreign}|[ref,foreign]], output?}. Result: text, kept, dropped[{index,start,end,reason}]. */
char *as_remap_subtitles(const char *request_json);

/* WAV silence scan (legacy audio_boundaries). Request: {path, thresholdDb? (-40)}. */
char *as_audio_bounds(const char *request_json);

/* Select foreign audio tracks. Request: {streams: probe-like, foreignTracks?: "all"|"primary"|"1,2",
   primaryIndex?, refLang?, foreignLang?, refStreamIndex?, foreignStreamIndex?}. */
char *as_select_tracks(const char *request_json);

/* Decode one audio stream to PCM s16le 48 kHz stereo (libswresample) and optionally write WAV.
   Request: {path, streamIndex?, sampleRate?, channels?, output?}. */
char *as_extract_audio(const char *request_json);

/* Iterative atempo + concat + start delay. Request: {foreignWav, anchors:[{ref,foreign}], output?,
   firstAdjustMs?, lastAdjustMs?, maxIterations?, targetPrecisionMs?}. */
char *as_sync_audio(const char *request_json);

/* Extract subtitle streams; remap text unless remap=false. Bitmap codecs are copied unchanged.
   Request: {path, outputDir, anchors?:[{ref,foreign}], remap?}. */
char *as_extract_subtitles(const char *request_json);

/* Phase 4: mux and publish. All three take UTF-8 JSON and return a schemaVersion 1 envelope. */

/* Copy every stream from the reference, append synced audio/subtitles, write a staging file
   and publish atomically. Request: {reference, output, audio?:[{path,language}], subtitles?:[{path,language}],
   codec?: "aac"|"ac3"|"copy", bitrate?: "192k", overwrite?, cleanTrackNames?, verifyReentrancy?}.
   Result: route, preservation[], inventory{streams,chapters,attachmentCount}. */
char *as_mux(const char *request_json);

/* Atomic rename of a staging file onto the destination. Request: {staging, destination, overwrite?}. */
char *as_publish(const char *request_json);

/* Copy the N audio/subtitle streams appended after the reference's own tracks.
   Request: {output, reference, audioCount?, subtitleCount?}. */
char *as_extract_synced(const char *request_json);

/* Phase 5: jobs, batch and local store. */

/* Run one job to completion (blocking). Request is a JobConfig JSON. */
char *as_job_run(const char *request_json);

/* Scan SxxExx pairs. Request: {refDir, foreignDir}. */
char *as_batch_scan(const char *request_json);

/* Scan and run each pair. Request: JobConfig with refDir/foreignDir/outputDir. */
char *as_batch_run(const char *request_json);

/* Open the SQLite queue and convert in-flight rows to interrupted/completed. Request: {path}. */
char *as_store_open(const char *request_json);

/* Read one job row. Request: {id, path?}. Includes checkpoint and config. */
char *as_job_status(const char *request_json);

/* Resume a paused, interrupted or failed job. Request: {id, path?}. */
char *as_job_resume(const char *request_json);

/* List jobs in the SQLite queue. Request: {path}. */
char *as_job_list(const char *request_json);

/* Cooperative pause/cancel. Request: {id, action: "pause"|"cancel", path?}. */
char *as_job_control(const char *request_json);

/* Build a 60s MP4 preview (six 10s dialogue clips) with H.264 stream copy and AAC audio.
   Request: {path, output, audio?, audioStream?, subtitle?, speechStart?, speechEnd?, dbThreshold?}. */
char *as_preview(const char *request_json);

/* Update a stored job row. Request: {id, path?, status?, stage?, checkpoint?}. */
char *as_job_save(const char *request_json);

/* Insert a queued job without running it. Request is a JobConfig JSON (dbPath required). */
char *as_job_enqueue(const char *request_json);

/* Remove a job from the SQLite queue. Request: {id, path?}. Running work is cancelled and not rewritten. */
char *as_job_delete(const char *request_json);

/* Delete every job row. Request: {path?}. In-flight workers are cancelled and cannot rewrite. */
char *as_store_purge(const char *request_json);

/* Atomically claim a queued job for a worker. Request: {id, path?}. */
char *as_job_claim(const char *request_json);

/* Job status transition table used by the core and the UI. Request may be empty JSON. */
char *as_job_transitions(const char *request_json);

/* Structured JSONL diagnostics. Request: {root, minLevel?, retentionDays?}. */
char *as_log_open(const char *request_json);

/* Append one event. Request: {level, operation, stage, message, extra?, jobId?, batchId?}. */
char *as_log_event(const char *request_json);

/* Drain the async writer. Request may be empty JSON. */
char *as_log_flush(const char *request_json);

/* Update minLevel and/or retentionDays without reopening. */
char *as_log_configure(const char *request_json);

/* Join the writer thread and stop logging. Request may be empty JSON. */
char *as_log_close(const char *request_json);

/* GPU acceleration: adapters, capabilities, quarantine and session codecs. */
char *as_hw_info(const char *options_json);
char *as_hw_redetect(void);
char *as_hw_benchmark(const char *options_json);
char *as_hw_reenable(const char *combination_json);
char *as_hw_usage(void);
char *as_set_session_caps(const char *json_text);

#ifdef __cplusplus
}
#endif

