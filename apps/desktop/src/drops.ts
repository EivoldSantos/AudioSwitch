let handler: ((paths: string[]) => void) | null = null;

export function setDropHandler(next: ((paths: string[]) => void) | null): void {
  handler = next;
}

export function ingestDropped(paths: string[]): void {
  handler?.(paths);
}
