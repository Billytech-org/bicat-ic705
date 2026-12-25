'use client';
import { useEffect, useRef, useState } from 'react';

// The BillyBEAST web demo (public/ic705-beastweb/, IC705 repo web/www) in a frame that takes the demo's own height:
// the demo posts { beastwebHeight } to its parent (same origin only), so the frame never scrolls on its own.
export default function BeastDemoFrame({ src, title }: { src: string; title: string }) {
  const ref = useRef<HTMLIFrameElement>(null);
  const [h, setH] = useState(1180);
  useEffect(() => {
    const on = (e: MessageEvent) => {
      if (e.origin !== window.location.origin || e.source !== ref.current?.contentWindow) return;
      const v = Number((e.data || {}).beastwebHeight);
      if (v > 200 && v < 20000) setH(v);
    };
    window.addEventListener('message', on);
    return () => window.removeEventListener('message', on);
  }, []);
  return <iframe ref={ref} src={src} title={title} className="w-full block" style={{ height: `${h}px`, border: 0 }} />;
}
