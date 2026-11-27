export type PreviewClip = { start: number; duration: number };

export function previewToRef(time: number, clips: PreviewClip[]): number {
  if (!clips.length) return time;
  let acc = 0;
  for (const clip of clips) {
    const end = acc + clip.duration;
    if (time <= end) return clip.start + Math.max(0, time - acc);
    acc = end;
  }
  const last = clips[clips.length - 1];
  return last.start + last.duration;
}

export function refToPreview(time: number, clips: PreviewClip[]): number {
  if (!clips.length) return time;
  let acc = 0;
  for (const clip of clips) {
    const end = clip.start + clip.duration;
    if (time >= clip.start && time <= end) return acc + (time - clip.start);
    acc += clip.duration;
  }
  let best = 0;
  let bestDist = Number.POSITIVE_INFINITY;
  acc = 0;
  for (const clip of clips) {
    const dist = time < clip.start ? clip.start - time : time - (clip.start + clip.duration);
    if (dist < bestDist) {
      bestDist = dist;
      best = time < clip.start ? acc : acc + clip.duration;
    }
    acc += clip.duration;
  }
  return best;
}

export function referenceSpan(clips: PreviewClip[]): number {
  if (!clips.length) return 0;
  const last = clips[clips.length - 1];
  return last.start + last.duration;
}
