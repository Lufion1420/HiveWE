find_package(doctest CONFIG REQUIRED)

add_executable(HiveWE_tests
	test_main.cpp
	modification_tables_test.cpp
	object_data_io_test.cpp
	binary_writer_test.cpp
	mdl_reader_test.cpp
	mdx_camera_test.cpp
	mdx_light_test.cpp
	mdx_model_paths_test.cpp
	mdx_skin_test.cpp
	mdx_track_header_test.cpp
	asset_obfuscation_test.cpp
	protection_pipeline_test.cpp
	map_format_check_test.cpp
	mpq_extract_test.cpp
	map_body_check_test.cpp
	start_location_index_test.cpp
	map_settings_script_test.cpp
	preset_value_test.cpp
	item_globals_test.cpp
	unit_script_test.cpp
	sounds_test.cpp
	object_data_save_check_test.cpp
	ally_priorities_script_test.cpp
	map_info_weather_test.cpp
	trigger_variable_test.cpp
	script_string_escape_test.cpp
	map_save_failure_test.cpp
	theme_tokens_test.cpp
	selection_hit_points_test.cpp
	model_editor_logic_test.cpp
	tile_animation_test.cpp
	tileset_change_test.cpp
	imports_test.cpp
	world_undo_unsaved_test.cpp
	trigger_strings_literal_test.cpp
	gl_thread_pool_test.cpp
	saved_state_test.cpp
	script_preservation_test.cpp
	asset_usage_test.cpp
	map_backup_test.cpp
	map_archive_export_test.cpp
	lua_syntax_test.cpp
	trigger_category_tree_test.cpp
	object_data_unknown_fields_test.cpp
	missing_asset_fallback_test.cpp
	model_texture_source_test.cpp
	blp_test.cpp
	layer_animation_test.cpp
	mdx_layer_flipbook_test.cpp
	mdx_texture_remap_test.cpp
	mdx_merge_export_test.cpp
	model_folder_test.cpp
	billboard_test.cpp
	map_skin_test.cpp
	test_launch_test.cpp
	vscode_project_test.cpp
	preview_view_test.cpp
	wmpack_test.cpp
	wm_protected_test.cpp
	wmprotect_client_test.cpp
	wmprotect_process_test.cpp
	wmprotect_build_test.cpp
	wmprotect_setup_test.cpp
	model_import_paths_test.cpp
	model_import_plan_test.cpp
	model_import_execute_test.cpp
	import_object_test.cpp
	vfx_engine_seams_test.cpp
	vfx_composition_test.cpp
	vfx_playback_test.cpp
	vfx_effect_instance_test.cpp
	map_particles_test.cpp
	mdx_sequence_index_test.cpp
	particle_emitter2_test.cpp
	mdx_texture_animation_test.cpp
	mdx_viewer_leftovers_test.cpp
)

target_link_libraries(HiveWE_tests PRIVATE
	HiveWE_lib
	doctest::doctest
)

target_compile_definitions(HiveWE_tests PRIVATE
	MDL_FIXTURES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/fixtures/mdl"
	THEMES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../data/themes"
	TEST_MAP_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../data/test map"
	OVERRIDES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../data/overrides"
	WMPACK_FIXTURES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/fixtures/wmpack"
	WMPROTECT_STUB_EXE="$<TARGET_FILE:wmprotect_stub>"
)

# The fake packer of tests/wmprotect_process_test.cpp: a console program without HiveWE code, copied as wmprotect.exe by the tests.
add_executable(wmprotect_stub wmprotect_stub.cpp)
target_compile_features(wmprotect_stub PRIVATE cxx_std_23)
target_compile_definitions(wmprotect_stub PRIVATE UNICODE _UNICODE)
set_target_properties(wmprotect_stub PROPERTIES INTERPROCEDURAL_OPTIMIZATION OFF)
add_dependencies(HiveWE_tests wmprotect_stub)

# MSVC's LTCG code generator hits an internal compiler error (C1001 in blp.ixx / LNK1000
# IMAGE::BuildImage) when this target is built with whole-program optimization. Tests gain
# nothing from IPO, so disable it here instead of for the whole project.
set_target_properties(HiveWE_tests PROPERTIES INTERPROCEDURAL_OPTIMIZATION OFF)

include(doctest)
doctest_discover_tests(HiveWE_tests)

# Smoke check of `HiveWE --resave` (src/headless_resave.cpp): saves a copy of data/test map into the build folder, checks the
# output and the refusals (bad arguments, non-empty output, output inside the input). Reported as skipped when there is no
# data folder next to the exe, no Warcraft III CASC or no OpenGL 4.5 (exit 4), for example on CI.
add_test(NAME resave_smoke COMMAND ${CMAKE_COMMAND}
	-DHIVEWE_EXE=$<TARGET_FILE:HiveWE>
	"-DINPUT=${CMAKE_CURRENT_SOURCE_DIR}/../data/test map"
	-DOUTPUT=${CMAKE_CURRENT_BINARY_DIR}/resave_smoke_out
	"-DUNWRITABLE_W3A=${CMAKE_CURRENT_SOURCE_DIR}/fixtures/resave/unwritable_field.w3a"
	"-DUNKNOWN_BASE_W3U=${CMAKE_CURRENT_SOURCE_DIR}/fixtures/resave/unknown_base.w3u"
	"-DSKINNED_DOO=${CMAKE_CURRENT_SOURCE_DIR}/fixtures/resave/skinned_doodads.doo"
	"-DLUA_W3I=${CMAKE_CURRENT_SOURCE_DIR}/fixtures/resave/lua_map.w3i"
	"-DBROKEN_LUA_WCT=${CMAKE_CURRENT_SOURCE_DIR}/fixtures/resave/broken_lua_header.wct"
	"-DLUA_GOLDEN_WTG=${CMAKE_CURRENT_SOURCE_DIR}/fixtures/resave/lua_golden.wtg"
	"-DLUA_GOLDEN_WCT=${CMAKE_CURRENT_SOURCE_DIR}/fixtures/resave/lua_golden.wct"
	"-DLUA_GOLDEN=${CMAKE_CURRENT_SOURCE_DIR}/fixtures/resave/lua_golden.lua"
	-P ${CMAKE_CURRENT_SOURCE_DIR}/resave_smoke.cmake
)
set_tests_properties(resave_smoke PROPERTIES SKIP_REGULAR_EXPRESSION "RESAVE_SMOKE_SKIPPED" TIMEOUT 300)
