// Release data helpers of the installer: where the data is, small formatters, the patcher script loader, SHA-256.
import type { Firmware } from './types';

export const BASE = '/ic705-release';
export const STEP_NAMES: Record<string, string> = {
  input: 'Is it the official file?', container: 'Open the file and check its checksum', decode: "Unpack Icom's main program",
  compress: 'Pack the new main program', rebuild: 'Rebuild the file', verify: 'Is it exactly the tested file?',
  check: 'Boot-loop check: flash, RAM, A/B',
};
export const GROUP_NAME: Record<string, string> = { flash: 'Flash', ram: 'RAM', ab: 'A/B' };
export const kb = (n: number) => (n >= 1 << 20 ? `${(n / (1 << 20)).toFixed(1)} MB` : `${Math.max(1, Math.round(n / 1024))} KB`);
export const ICOM_VER: Record<string, string> = { '4.52': '1.40', '4.61': '1.41' };   // Icom header version -> firmware version
export const verOf = (f: Firmware) => f.version ?? '1.40';

export function loadScript(src: string): Promise<void> {
  return new Promise((res, rej) => {
    if (document.querySelector(`script[data-bt="${src}"]`)) return res();
    const s = document.createElement('script');
    s.src = src; s.async = true; s.dataset.bt = src;
    s.onload = () => res(); s.onerror = () => rej(new Error('could not load ' + src));
    document.head.appendChild(s);
  });
}

export async function sha256hex(d: Uint8Array | ArrayBuffer) {
  const h = await crypto.subtle.digest('SHA-256', d as ArrayBuffer);
  return Array.from(new Uint8Array(h)).map(b => b.toString(16).padStart(2, '0')).join('');
}
