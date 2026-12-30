# About credits

`src/web/credits.json` is the release's starting roster. On a robot, About reads
`/root/zigma-free/data/credits.json` if that file exists, otherwise the bundled
`/root/zigma-free/src/credits.json`. To change the roster by hand, copy the
bundled file to the data path and edit that copy. The data copy survives updates
and is not compared with a release hash. The bundled copy is part of the normal
release package integrity checks; only the editable data copy takes precedence.
No robot access is needed to edit the source roster for a future release.

The JSON must contain `version: 1` and three arrays of GitHub usernames:
`code`, `firmware`, and `issues`. Entries must be valid GitHub usernames,
case-insensitively unique within each array, and each array is limited to 64
names. The agent rejects duplicate JSON keys, malformed data, symlinks, and files
larger than 16 KiB. An invalid data copy produces an error in About so it can
be corrected; it is never evaluated as HTML or JavaScript.

## Attribution checked on 20 December 2026

- **Code:** `DoerakkerHA` and `isabekov` appear as authors of merged changes in
  the public Git history. Open pull requests by `isabekov` were not counted as
  merged work.
- **Firmware or firmware data:** `nahmanides` (#1, Puron), `BjornSlip` (#6,
  Zigma), `RomanZw` (#3, #8 and #16, Puron/RoboJet), `hijmekarels-png` (#4,
  Zigma), `SoiledBrush` (#9, OKAMI), `achrneu-dot` (#10, Zigma), and `dedmamn`
  (#15, OKAMI) are linked to received variant images in the private archive.
  `Forfoxy` (#12) shared ABIR X8 firmware data in a public issue comment.
  The label covers both complete images and useful firmware data; it does not
  claim that every person supplied a complete NOR image.
- **Issues:** All 32 public issues were reviewed, including closed issues. The
  `issues` list contains their 23 distinct authors. This category thanks people
  for reports and collaboration without implying that every reporter supplied
  firmware. A GitHub issue alone does not establish a dump contribution.

Issue references: <https://github.com/bultza/zigma-spark-980-free/issues>.

## Review for v1.2.2 — 30 December 2026

The release roster was checked against all public issue authors, repository
contributors and merged pull requests. Existing attributions for code supplied
outside merged pull requests and for verified firmware data were preserved.

- **Polish interface:** thanks to [RomanZw](https://github.com/RomanZw) for the
  translation and follow-up improvements ([#67](https://github.com/bultza/zigma-spark-980-free/pull/67),
  [#69](https://github.com/bultza/zigma-spark-980-free/pull/69)). Polish ships in
  v1.2.2 after being deliberately omitted from the v1.2.1 package.
- **Web interface redesign:** thanks to [shiny-spark](https://github.com/shiny-spark)
  for the responsive interface and themes ([#70](https://github.com/bultza/zigma-spark-980-free/pull/70)).
- **Community clients:** thanks to [zugr09](https://github.com/zugr09) for the
  Android app and Zigma Spark Wear ([#72](https://github.com/bultza/zigma-spark-980-free/issues/72)).
- **Reports and testing:** thanks to the issue reporters and firmware contributors
  listed in About, including the follow-up reports on maps, installation and
  firmware recognition. A report or a new model name does not by itself establish
  firmware compatibility.

Open pull requests, including #25, #45, #75 and #76, are not counted as merged
features in this release. The quick floor switching and per-room cleaning-pass
proposals remain outside the v1.2.2 package.
