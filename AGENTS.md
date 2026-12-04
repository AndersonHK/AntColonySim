# AntColonySim repository instructions

## Runtime precision and compatibility

- Use the native precision of a migrated value throughout the running game. This applies to hunger, scent and every future precision migration. Carry the native units through storage, accessors, snapshots, simulation decisions, thresholds, arithmetic and transfers. Use wider intermediates when an operation needs them.
- Name runtime quantities for what they measure, such as `queenReserve` and `scent`. Native precision is the default. Use `DOS` to qualify the old representation and confine it to its save/load boundary. Fix any runtime caller that still uses that representation. Avoid `Raw` or `Legacy` qualifiers for normal runtime values.
- Convert legacy values on input and encode them on output, at the boundary that owns the external format. Preserve each DOS field's actual width, range and special values. Document the scale, rounding and saturation rules there.
- Supply native values to the HUD and renderer. Perform graphical scaling, bar fill and palette selection in the shader. Keep formatted text and pixel values at the display boundary. Maintain one authoritative simulation value.
- Test fractional or intermediate values that the old format cannot represent, as well as endpoint and save/load behavior.

## Existing code

The interactive application requires hardware Vulkan presentation on every platform. Report initialization and presentation failures. Headless simulation checks and test-only reference images can run without a GPU.

Apply the repository's style and architecture rules retroactively to existing code encountered while working. Correct violations in the relevant code and callers, and verify the behavior through their normal entry points.
