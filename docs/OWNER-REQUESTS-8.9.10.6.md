# Appearance regressions after 8.9.10.6

Historical engineering record. The changes were tracked for 8.9.10.7 and the original record links the follow-up to 8.9.10.10. This summary does not certify the current Linux build.

## Password manager
Use the shared radius token for site rows without changing the table layout. Check normal, focused and selected rows and verify that the update survives generation from the UI sources.

## Browser chrome background
Keep the configured chrome background on internal pages only when that option is enabled. Recheck New Tab and system pages, ordinary sites, and transitions between them. The background choice must not affect tab layout or site content. The relevant controls are background.chrome and background.chromeService in the design settings.

## Audio visualization
Use the shared corner treatment on the visualizer cards. Support the audioVizVolume preference independently of the frequency response: keeping volume sensitivity enabled should not flatten the frequency visualization, and turning it off should not disable the visualization. Verify the preference survives a restart and does not change audio playback.

## Regression checks
Regenerate the shared UI; inspect both default and customized themes. Test one ordinary page and one internal page before inspecting settings and shared popup styles.

## Acceptance details

- In the password manager, add several local synthetic sites. Check the first and last site rows, switching selection, and keyboard focus at the default radius and at a non-default radius. Keep the existing border token and the shared radius fallback. View the generated page, not just the source fragment.
- With background.chrome configured and background.chromeService off, navigate from an internal page to a normal page and back, then switch between tabs. Toggle background.chromeService and repeat. Recheck the menu, download, shield and session surfaces so the scope change does not leak into unrelated overlays.
- In the audio visualizer, compare quiet and louder sections with comparable spectral content, first with audioVizVolume enabled, then disabled. With weighting disabled the spectrum must still react to frequencies. Repeat after reloading the same settings, confirm that radius changes apply to the visualizer cards, and check that disabled weighting does not affect playback.

[Audio visualizer API](AUDIO-VISUALIZER-API.md)
