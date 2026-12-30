# Web interface

## Local API documentation

The robot serves `api.html` at `/api` and `/api/`, and `openapi.json` at
`/api/openapi.json`. These fixed documentation files are readable without the
robot access password. Data and command routes still require the Bearer header.
Keep the page and schema aligned with the implemented routes, especially the
`area_clean_max` capability and the absence of persistent named areas.

## Interface languages

The source includes English, Spanish, German, Polish and Russian. All language
files are included automatically in new packages, without release-specific
exclusions. The published v1.2.1 omitted Polish for legacy updater compatibility;
it is included from v1.2.2 onward. New packages require the updater installed by
v1.2.1. The robot lists
language files in its web directory at runtime. To add French, copy a regular
JSON file named `lang-fr.json` to `/root/zigma-free/src/` over SSH, then reload
the web page. The Language selector in Settings shows the new language
automatically. No manifest edit, package rebuild or robot update is needed.
Language files added to this repository with the same filename pattern are
included automatically in subsequent deployment packages and updates.

The filename must be `lang-xx.json`, with a two-letter lowercase language code.
Use the keys in `lang-en.json` and translate only the values. Missing keys fall
back to English; if English also lacks a key, the key is displayed. An explicit
empty value is allowed for suffixes. Keep placeholders such as `{0}` and the
HTML markup in translated values. Preserve command identifiers and other
machine-readable terms. Install the file atomically (copy to a temporary name,
then rename it) so the browser cannot read a partially written dictionary.

The browser stores its choice locally and reloads the interface when it
changes. Updates replace the five built-in packs and leave additional
`lang-xx.json` files in the robot's web directory untouched. A fresh
installation has only the built-in packs.

`lang-sources.json` maps English text in the initial HTML to dictionary keys.
Dynamic messages in `app.js` and `nor.js` use `t(key)` or `tf(key, ...values)`.
The initial German values came from the text changes in PR #44; its application
logic was not incorporated. The Spanish pack is maintained separately.

Web password recovery is also available in the physically activated pairing portal.
Open the robot setup network and use **Web password** to enter and repeat a new
password (12–128 printable ASCII characters without spaces); the old password is
not required there. Save it before changing Wi-Fi. The running web agent reloads
the credential for each authenticated request, so previous passwords and web
sessions immediately lose access. Cancelling Wi-Fi setup does not undo a saved
password. Existing SSH keys remain unchanged. The network service uses
`/root/zigma-free/data/access.token` by default; `--web-access-key` overrides this
path for installations using a different data directory.

Local regression tests: `make -C src/robot test-pairing-password`.

### Maintaining contributor credits

`credits.json` keeps the About page credits in the `code`, `firmware` and `issues` arrays. A person may appear in more than one group; retain previous names and avoid case-insensitive duplicates within a group. Firmware credits include shared dumps and diagnostic firmware data.

`last_reviewed_at` is an ISO 8601 UTC timestamp through which GitHub contributions have been reviewed. For the next update, review issues and pull requests **updated at or after** that timestamp, including new comments, reviews and reopened older discussions. Use the review start time as the next cutoff so changes arriving during the review are picked up next time. Advance the timestamp only after completing the review; it is a review cutoff, not the package build date. The initial dated review covered the full issue and pull request history.

## Room names and experimental clearing

Room names are Zigma Free labels saved on the robot through `PUT /api/rooms/label`.
Empty labels restore the default. Within the current map, names are associated only
with room numbers. Geometry, room signature, dimensions and split/merge operations
do not reset names for numbers that remain present. Only names whose numbers
disappear are removed (and do not return if those numbers are reused later).
Changing or restoring a map resets all names. No name migration is attempted.

`room_clear` is separate from split/merge/clean. Its experimental button is shown
only when `/api/rooms` advertises `clear_available`: currently the exact Zigma
Issue04 app/navigation pair (also used by the documented FW4.5.56/Issue34 cases).
Original Caccamora/Ciccio, UART, Puron, RoboJet and X-Style are not enabled for
clearing by analogy. Their native clear handlers still require direct review.
The server requires an idle robot, current map context and `confirm:true`.
An uncertain attempt is persisted before dispatch to prevent duplicate retries.
It remains `clear_unconfirmed` until a later layout change; even `clear_changed`
is not a claim that the result survives reboot. The browser asks for confirmation.
No map reset or binary map-file editing is used to emulate deleting rooms.
