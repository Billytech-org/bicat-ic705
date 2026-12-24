// Types of the release data: public/ic705-release/<REL>/release.json and settings.json, made by the IC705 repo's
// tools/mksite_ic705.py (docs/SITE_INSTALLER.md there).
export type { Choice, SchemaKey, SchemaFile, Schema, Profile } from './cfgwrite';
export type Check = { id: string; group: string; name: string; ok: boolean; detail: string };
export type Gate = { result: string; date: string; runs: { fill: string; pass: boolean }[] } | null;
export type Firmware = {
  id: string; kind: 'bicat' | 'factorykey'; region: string; fw?: string; version?: string; patch: string; input_md5: string; input_file: string;
  output_md5: string; out_name: string; gate: Gate; checks: Check[]; offered: boolean;
  output_sha256?: string;    // the tested file's SHA-256 (the card check; older release data has none)
  hold?: boolean;            // this choice is held (mksite --hold-fw): it needs the hold tick, like a held release
};
export type App = {
  key: string; title: string; group: string; files: string[]; page: string | null; default: boolean;
  standard: boolean; role: string; requires: string[]; bytes: number;
  licence?: string; needs_t2?: string | null; credits?: [string, string | null][];
};
export type Release = {
  release: string; made: string; hold: boolean; licence: string; firmware: Firmware[]; apps: App[];
  shared: { file: string; with: string[]; page: string | null; role: string }[];
  files: Record<string, { size: number; sha256: string; href: string }>; groups: [string, string][];
  bicat_cfg: string; user_files: string[]; card_bytes: number; settings?: { href: string; sha256: string };
};
export type IcomFile = { name: string; data: Uint8Array; md5: string; kind: string; region: string };
export type Run = { step: string; frac: number; done: string[] };
export type Built = { fw: Firmware; output: Uint8Array | null; checks: Check[]; ok: boolean; err?: string; sha256?: string };
export type CardFile = { path: string; data: Uint8Array; user?: boolean };
