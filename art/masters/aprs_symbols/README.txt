BILLYBEAST / HELLBILLY APRS SYMBOLS — original pictogram set

INSTALL INPUT
Copy art/incoming/aprs_symbols/ into the matching repository path.
182 individual RGBA PNG masters, 96 x 96, plus delivery.csv.
76 primary, 70 alternate, 36 overlay characters. IDs and sheet placement
are based on the supplied request, not an independently loaded CSV.

REVIEW FILES
aprs_p_master_sheet.png / aprs_a_master_sheet.png: 1536 x 576 transparent
sheets in exact ASCII cell order. Undefined cells are empty.
contact_sheet_24px.png: true 24-pixel sprites on three requested backgrounds,
using box filtering and simulated ARGB4444 channel quantization.
device_size_review.png: 16 and 24 pixel comparison, nearest and box filters.
overlay_examples.png: 12 example compositions at 24 px plus enlarged previews.

QA
All IDs are unique and present; every PNG opens as RGBA, is 96 x 96,
has a transparent corner and an alpha bounding box within the center 88 x 88.
Every image remains nonempty at both device sizes under both resamplers.
The symbols use original programmatically authored vector geometry and flat
colors. The overlays use condensed bold lettering with a slashed zero and
custom bar-style I; the exact Hellbilly wordmark font was not provided.
A few symbols with inherently narrow silhouettes (aircraft, flags, tornado,
etc.) or defining center markings cannot maintain a completely flat 40 x 40
center. Some alternate meanings are abstracted into generic pictograms.
Review at device size before finalizing. No emulator/hardware tests performed;
no SYMBOLS.PAK or rotation files are produced in this artwork delivery.
