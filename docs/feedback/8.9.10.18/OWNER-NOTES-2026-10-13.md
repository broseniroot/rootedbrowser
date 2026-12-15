# 8.9.10.18 design form checks

Use descriptive labels and examples for user-facing design fields. Keep implementation names in the [Design API reference](../../../app/docs/ROOTED-DESIGN-API.md) and [custom effects plan](../../CUSTOM-EFFECTS-PLAN.md), rather than making users infer behavior from internal keys.

Test the descriptions, titles and placeholder text in the Design form with and without a custom effect, and verify that saving a setting does not change an unrelated popup surface. Native popup visibility remains a separate desktop check.
