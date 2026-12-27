import Link from 'next/link';
import Reveal from '@/components/Reveal';
import Installer from '@/components/ic705/Installer';
import { CONTACT_EMAIL } from '@/lib/site';

export const metadata = {
  title: 'Install B-ICAT on the IC-705: patcher and SD-card builder — Billy Alexander',
  description:
    "Patch your own copy of Icom's IC-705 firmware in your browser, check the result can't boot-loop, and build the SD card with the apps you pick. Nothing is uploaded.",
};

const CHECKS: [string, string, string][] = [
  ['Flash', 'Built file opens like the radio opens it', "Same size as Icom's file, header and the other processors' firmware untouched, internal checksum right."],
  ['Flash', "Fonts, DSP and resource areas are Icom's, unchanged", 'Only the main program changes. Everything after it is compared with your file.'],
  ['Flash', 'Boot block is a known block', "The boot block exists once in the radio. Only Icom's own block or the frozen B-ICAT boot-key block (MD5 6057284e…) is allowed. Anything else could leave the radio unable to start."],
  ['Flash', 'Update goes to the other slot', "The A/B tag is in place, so Icom's updater writes the slot that isn't running and keeps your current firmware in the other one."],
  ['Flash', 'Main program unpacks to the tested image', "The page unpacks the new program from the built file, as the radio's loader will, and compares it with the image that was tested."],
  ['Flash', 'Main program fits its flash slot', 'Packed size against the 2.3 MB slot.'],
  ['Flash', 'Whole file is the tested file', 'MD5 of the result equals the MD5 the release was tested with.'],
  ['RAM', 'Starts from random RAM', "A program that only starts when its RAM happens to be zero runs fine in an emulator, which starts with zeroed RAM, and loops or hangs on a real radio, which doesn't. Every B-ICAT file is now booted in the emulator four times with RAM filled with garbage first (three random fills and all-ones): it must reach the main screen, run two apps and log zero faults. The page only offers a file whose exact MD5 passed."],
  ['A/B', 'Boot key in the boot block', 'Hold POWER at a cold power-on: the other slot starts, for one boot. Your way back if a build ever misbehaves.'],
];

export default function Install() {
  return (
    <article className="py-16 max-w-3xl">
      <Reveal>
        <p className="text-sm text-white/40">
          <Link href="/gear/" className="hover:text-white">Gear</Link> /{' '}
          <Link href="/ham/icom/ic705/" className="hover:text-white">Icom IC-705</Link> / Install
        </p>
        <h1 className="text-4xl font-extrabold tracking-tight mt-2">Install B-ICAT: patcher and SD-card builder</h1>
        <p className="text-white/70 text-lg mt-4">
          This page turns <em>your own</em> copy of Icom's official IC-705 firmware file into a B-ICAT firmware file,
          checks that it can't leave the radio in a boot loop, and builds the SD card with the apps you choose. It all
          runs in this browser tab. Your file is never uploaded, and no Icom firmware is ever stored or sent from this site.
        </p>
      </Reveal>

      <Reveal delay={0.05}>
        <section className="prose-bt mt-8">
          <h2>Why do I have to bring Icom's file?</h2>
          <p>
            Icom's firmware is Icom's. I don't host it, and I don't hand it out. What this site sends you is a patch that
            holds only my own code, plus the patcher that applies it. You download the official file from Icom yourself,
            and your browser puts the two together on your computer. Each patch names the exact MD5 of the Icom file (1.40 or
            1.41) it was made for, so it refuses anything else, including a damaged download.
          </p>
          <h2>Before you start</h2>
          <ul>
            <li>
              <strong>Back up.</strong> Step 0 of the wizard below walks you through the three backups: the BACKUP app
              (with B-ICAT already on the radio), Icom's own Save Setting, and for a first install the only full backup,
              a read of the flash chip with an SOIC-8 clip and a programmer. Without it, you depend on the radio's second
              firmware slot and the boot key.
            </li>
            <li><strong>Firmware 1.40 or 1.41.</strong> Check MENU › SET › Others › Information for your radio's type (E or J), and patch Icom's file of that type. Install Icom's 1.41 first if the radio runs an older version.</li>
            <li><strong>Power.</strong> For the update itself: a 13.8 V supply <em>and</em> a charged battery. No USB power, no power bank. Don't touch POWER until the radio has restarted.</li>
            <li><strong>SD card.</strong> Best a small card (32 GB or less), freshly formatted in the radio (FAT32). Copy your backups off it first.</li>
            <li><strong>First install.</strong> Install the &quot;Icom + boot key&quot; file first, then B-ICAT. Step 2 explains why.</li>
            <li><strong>Browser.</strong> Any current desktop browser works. Writing straight to the SD card needs Chrome or Edge on a Mac or Linux computer; on Windows and everywhere else you get a zip.</li>
          </ul>
        </section>
      </Reveal>

      <div className="mt-8">
        <Installer />
      </div>

      <Reveal delay={0.05}>
        <section className="prose-bt mt-12">
          <h2>After the wizard: install it on the radio</h2>
          <ol className="list-decimal pl-6 text-[#b9c2cc] space-y-1">
            <li>Card in the radio. DC supply and a charged battery. Don't touch the radio or the cables until it has restarted.</li>
            <li>MENU › SET › SD Card › Firmware Update. Read Icom's two warning pages and confirm.</li>
            <li>"Make a backup on the SD Card first?": <strong>YES</strong>, and wait.</li>
            <li>Pick the file from step 2 (<code>705EBICT.dat</code>, or <code>705EFKEY.dat</code> for the boot key only). Every <code>.dat</code> in <code>IC-705\</code> is listed.</li>
            <li>"Start updating?": touch and hold YES for 1 second. The radio checks the file, writes the slot that isn't running and restarts.</li>
            <li>With B-ICAT: a HOMEBREW item in the menu opens the apps on the card.</li>
          </ol>
          <p>
            BillyBEAST's maps aren't part of the card build. Make them for your area with the{' '}
            <Link href="/ham/icom/ic705/maps/">map maker</Link>, which runs in your browser like this page.
          </p>
          <p>
            Every step with pictures, and what each app and setting does: the{' '}
            <Link href="/ham/icom/ic705/manuals/">Quick Start Guide and the Operating Manual</Link> (PDF).
          </p>
          <h2>The boot block: one write, once</h2>
          <p>
            Every build here carries the boot key, which lives in the radio's boot block. That block exists only once.
            The first time you install one of these files, Icom's updater rewrites it at the very start of "Updating MAIN
            CPU firmware", in about a quarter of a second to just over a second. A power cut in that moment leaves the
            radio with no boot code, and only a flash programmer brings it back. Use the power set-up above and keep your
            hands off. Later builds carry the same block, so the updater skips it. Icom's own file writes Icom's block back.
          </p>
          <h2>The boot key, and the way back</h2>
          <p>
            The IC-705 keeps two firmware slots. After the update, the new firmware runs from one, and what you had before
            stays in the other. To start the other slot once: take out DC and the battery, hold POWER, connect DC, and keep
            holding. After about 2.5 s the Power LED blinks fast: let go. A slow blink means the other slot doesn't look
            bootable, and the radio starts as usual.
          </p>
          <p>
            If the radio freezes and POWER does nothing, take out the battery and unplug DC. Then start the other slot as
            above. Never do this while Icom's updater is running.
          </p>
          <p>
            The previous release stays on this page too, as a small link above the wizard. Use it if the current release
            gives you trouble.
          </p>
          <p>
            To go back for good, run the same Firmware Update with Icom's own file (e.g. <code>705E141.dat</code>), which
            also removes the boot key. Or use the "Icom + boot key only" build: factory firmware, and the key stays.
          </p>

          <h2>What the checks mean</h2>
          <p>
            A file is offered only if every check passes. The same checks run on my machine before a release goes on
            this page, and again in your browser on the file you build.
          </p>
        </section>
        <table className="mt-2 w-full text-sm">
          <tbody>
            {CHECKS.map(([g, name, what]) => (
              <tr key={name} className="border-t border-white/10 align-top">
                <td className="py-2 pr-3 text-white/40 whitespace-nowrap">{g}</td>
                <td className="py-2 pr-3 text-white/85 font-medium">{name}</td>
                <td className="py-2 text-white/60">{what}</td>
              </tr>
            ))}
          </tbody>
        </table>

        <section className="prose-bt mt-10">
          <h2>The small print</h2>
          <ul>
            <li>
              B-ICAT is my own code, free for noncommercial use on your own radio under the B-ICAT Personal-Use Licence
              (see the <Link href="/licence/">licence page</Link>, the{' '}
              <a href="https://github.com/Billytech-org/bicat-ic705/blob/main/LICENSE">licence text</a> and the{' '}
              <a href="https://github.com/Billytech-org/bicat-ic705">source</a>). It comes as is, without any warranty. You install it on your own radio at your own risk.
            </li>
            <li>Icom and IC-705 are trademarks of Icom Inc. B-ICAT is an independent project, not made, endorsed or supported by Icom.</li>
            <li>Apps transmit only when you allow it (<code>tx=1</code>). Staying within your licence is up to you.</li>
            <li>The patcher on this page is written from my own specification and tested against 41 test vectors, the same as the command-line versions.</li>
            <li>Questions: <a href={`mailto:${CONTACT_EMAIL}`}>{CONTACT_EMAIL}</a>.</li>
          </ul>
        </section>
      </Reveal>
    </article>
  );
}
