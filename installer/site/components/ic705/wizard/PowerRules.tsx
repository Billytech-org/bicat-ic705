'use client';
// The power rules for Icom's update, on the steps where the user gets the firmware file (2: Save, 7: on the card).
export default function PowerRules() {
  return (
    <div className="mt-4 rounded-lg border border-amber-300/50 bg-amber-300/10 p-3 text-sm text-amber-100" data-testid="power">
      <b>When you run Icom's update on the radio</b>
      <ul className="mt-1 ml-4 list-disc space-y-0.5">
        <li>Battery charged, and the 13.8 V DC supply connected. No USB power, no power bank.</li>
        <li>Don't touch POWER, the battery or the cables until the radio has restarted.</li>
        <li>At Icom's &quot;Start updating?&quot;, touch and hold [YES] for 1 second.</li>
        <li>If the radio freezes after it restarts and POWER does nothing: take out the battery and unplug DC, then use
          the boot key (below the wizard). Never do this while Icom's update is running.</li>
      </ul>
    </div>
  );
}
