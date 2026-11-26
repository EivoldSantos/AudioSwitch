/** Pareamento SxxExx igual ao AVSync_batch.py: um codigo por arquivo, maiusculo, primeira ocorrencia. */

const CODE = /S\d{2}E\d{2}/i;
export const VIDEO_EXTENSIONS = [".mkv", ".mp4", ".avi", ".mov", ".ts", ".webm"];

export type EpisodePair = {
  id: string;
  ref: string;
  foreign: string;
  output: string;
};

export type PairPreview = {
  pairs: EpisodePair[];
  unmatchedRef: string[];
  unmatchedForeign: string[];
  ignoredRef: string[];
  ignoredForeign: string[];
  duplicateRef: string | null;
  duplicateForeign: string | null;
};

function parseList(files: string[]): { map: Map<string, string>; ignored: string[]; duplicate: string | null } {
  const map = new Map<string, string>();
  const ignored: string[] = [];
  for (const file of files) {
    const match = file.match(CODE);
    if (!match) {
      ignored.push(file);
      continue;
    }
    const id = match[0].toUpperCase();
    if (map.has(id)) return { map, ignored, duplicate: id };
    map.set(id, file);
  }
  return { map, ignored, duplicate: null };
}

export function pairEpisodeFiles(refFiles: string[], foreignFiles: string[]): PairPreview {
  const ref = parseList(refFiles);
  const foreign = parseList(foreignFiles);
  if (ref.duplicate || foreign.duplicate) {
    return {
      pairs: [],
      unmatchedRef: [],
      unmatchedForeign: [],
      ignoredRef: ref.ignored,
      ignoredForeign: foreign.ignored,
      duplicateRef: ref.duplicate,
      duplicateForeign: foreign.duplicate,
    };
  }
  const pairs: EpisodePair[] = [];
  const unmatchedRef: string[] = [];
  for (const [id, name] of [...ref.map.entries()].sort(([a], [b]) => a.localeCompare(b))) {
    const other = foreign.map.get(id);
    if (other) pairs.push({ id, ref: name, foreign: other, output: name });
    else unmatchedRef.push(`${id} (${name})`);
  }
  const unmatchedForeign: string[] = [];
  for (const [id, name] of foreign.map) {
    if (!ref.map.has(id)) unmatchedForeign.push(`${id} (${name})`);
  }
  return {
    pairs,
    unmatchedRef,
    unmatchedForeign,
    ignoredRef: ref.ignored,
    ignoredForeign: foreign.ignored,
    duplicateRef: null,
    duplicateForeign: null,
  };
}
