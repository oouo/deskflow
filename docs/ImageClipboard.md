<!--
SPDX-FileCopyrightText: (C) 2026 Deskflow contributors
SPDX-License-Identifier: MIT
-->

# Image clipboard builds for Windows and macOS

Based on Deskflow v1.27.0 and the clipboard changes in
[deskflow/deskflow#10201](https://github.com/deskflow/deskflow/pull/10201)
at b7ce2c4. This branch retains the v1.27.0 settings and size limit. These are community
test builds without the upstream release team's signature or notarization.

## Use matching packages

- Download the single Windows x64 setup EXE or the macOS DMG directly from the workflow.
  The EXE embeds the service installer. The default Mac build supports Apple Silicon and Intel on
  macOS 14 or newer. It uses local ad-hoc signatures and has no Developer ID or Apple notarization.
  Keep the previous installer and settings for rollback.
- Use packages built from the same application source on both computers. A CI-only retry
  may produce a different package number. Older peers ignore the new image format IDs.
- Enable clipboard sharing on the server. The existing limit covers the entire serialized
  clipboard, including text, HTML, image data and framing. For example, a 32 MiB limit can
  accommodate most screenshots. The default is still 3 MiB. Adjust clipboardSize in the
  server settings and reconnect the client after changes.
- Copy image content from an image viewer, screenshot tool or chat app. File lists from
  Explorer or Finder are outside the clipboard protocol. Images can exceed the configured
  transfer limit or the decoder pixel budget. Only pair trusted computers.

## Acceptance checks

1. Copy a screenshot on Windows. Move to the Mac and use New from Clipboard in Preview.
   Copy a screenshot on macOS. Move back and paste into Paint and an image-capable chat composer.
2. Try a transparent PNG, JPEG, image with text, and plain multiline text in each direction.
   Compare dimensions and colors. Some apps use opaque BMP fallbacks.
3. Leave a large bitmap on Windows. Cross the boundary several times. Check the pointer
   stays on the target and that each crossing does not trigger another full bitmap read.
4. Copy a new item during image conversion. Check the latest item arrives and that
   an over-limit image does not replace the receiving clipboard with an empty image.
5. To roll back, stop both test builds and restore the previous pair and original size limit.
