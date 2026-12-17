$(eval $(call register_device,ifx,kUnitIntellifex))
ISLAND_TEST_EFFECTS += { kUnitIntellifex, "ifx_pitch" },
IDLE_TEST_EFFECTS += { kUnitIntellifex, "ifx_reverb" },
RESET_TEST_EFFECTS += { kUnitIntellifex, "ifx_chorus_reverb" }, { kUnitIntellifex, "ifx_reverb" },
