Scriptname ArousalDrips Native Hidden
{Arousal Drips 0.9.1 - read-only state for other mods (native, F4SE plugin ArousalDrips version 20+).
 Check F4SE.GetPluginVersion("ArousalDrips") >= 20 before calling.}

int Function GetDripState() global native
{0 = not dripping (arousal below the threshold, no female player model, effect off),
 1 = dripping,
 2 = would drip, but something worn covers the outlet (no new drips).
 Updated by the plugin several times a second; the clothing check runs once a second.}
