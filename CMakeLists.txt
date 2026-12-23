function(korz_caliper_legacy_pairing)
  if(TARGET subsys__bluetooth__host)
    target_compile_options(subsys__bluetooth__host PRIVATE
      -include ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/src/legacy_pairing.h)
  else()
    message(FATAL_ERROR "korz-caliper: Bluetooth host library target not found")
  endif()
endfunction()

if(CONFIG_KORZ_CALIPER)
  zephyr_library()
  zephyr_library_sources(src/caliper_link.c src/caliper_hogp.c src/caliper_keys.c src/caliper_vkeys.c)
  zephyr_library_sources_ifdef(CONFIG_KORZ_CALIPER_BEHAVIOR src/behavior_caliper.c)
  zephyr_include_directories(include)
  zephyr_library_include_directories(${APPLICATION_SOURCE_DIR}/include)
  # config/caliper_config.h (the user-editable settings) lives in the ZMK config dir
  zephyr_library_include_directories(${ZMK_CONFIG})

  # ZMK's split central starts and stops the scanner for the halves. The caliper needs it too,
  # so both calls go through src/caliper_link.c, which shares one scan between them.
  zephyr_ld_options(-Wl,--wrap=bt_le_scan_start -Wl,--wrap=bt_le_scan_stop)

  if(CONFIG_KORZ_CALIPER_LEGACY_PAIRING)
    # ZMK selects BT_SMP_SC_PAIR_ONLY. Undo it for the Bluetooth host library only: this header
    # is force-included after Zephyr's autoconf.h and #undefs the symbol (see the header).
    korz_caliper_legacy_pairing()
    if(CONFIG_BT_SMP_MIN_ENC_KEY_SIZE GREATER 7)
      message(WARNING "korz-caliper: legacy pairing is on but CONFIG_BT_SMP_MIN_ENC_KEY_SIZE is "
        "${CONFIG_BT_SMP_MIN_ENC_KEY_SIZE}; legacy devices often use 7. Add "
        "CONFIG_BT_SMP_MIN_ENC_KEY_SIZE=7 to the .conf if pairing still fails.")
    endif()
  endif()

  if(CONFIG_ZMK_SPLIT_BLE_CENTRAL_BATTERY_LEVEL_FETCHING)
    # ZMK reports a battery level for every central-role link that drops, the caliper's too,
    # with an invalid half number. The guard in caliper_link.c drops those (see there).
    zephyr_ld_options(-Wl,--wrap=zmk_split_transport_central_peripheral_event_handler)
  endif()
endif()
