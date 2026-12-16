cmake_minimum_required(VERSION 3.5)
project(UA_source)

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")

# Anonymous usage stats (docs/usage-stats.md): the build identifier sent in crash reports (the source
# commit of a release build; "dev" for local builds) and the test-only crash switch (never in releases).
set(UA_BUILD_ID "dev" CACHE STRING "Build identifier for crash reports (e.g. the source commit)")
set(UA_RELEASE_LABEL "" CACHE STRING "Shown after the version number for a test release, e.g. beta 2 (empty for a final release)")
# Network games are played only between exactly the same build (net_join.h). A build without an explicit id (a
# development build) is named after its source commit, "dev-<12 hex>", so development builds of one commit play
# together on every platform and never with a release; without a checkout it is "dev-unknown", which plays with
# nobody. Releases pass the commit itself (packaging/release-id.sh).
if(UA_BUILD_ID STREQUAL "dev" OR UA_BUILD_ID STREQUAL "")
	execute_process(COMMAND git rev-parse HEAD WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
		OUTPUT_VARIABLE _ua_commit OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET RESULT_VARIABLE _ua_git)
	if(_ua_git EQUAL 0 AND _ua_commit MATCHES "^[0-9a-f]+$")
		string(SUBSTRING "${_ua_commit}" 0 12 _ua_commit)   # a fixed prefix of the full id, as release-id.sh
		set(UA_BUILD_ID "dev-${_ua_commit}")
	else()
		set(UA_BUILD_ID "dev-unknown")
	endif()
endif()
if(NOT UA_BUILD_ID MATCHES "^[A-Za-z0-9._+-]+$" OR UA_BUILD_ID MATCHES "^.{41}")
	message(FATAL_ERROR "UA_BUILD_ID may hold letters, digits and . _ + - (40 at most)")
endif()
if(NOT UA_RELEASE_LABEL MATCHES "^[A-Za-z0-9 .+-]*$" OR UA_RELEASE_LABEL MATCHES "^.{25}")
	message(FATAL_ERROR "UA_RELEASE_LABEL may hold letters, digits, space and . + - (24 at most)")
endif()
option(UA_TEST_HOOKS "Test builds: UA_TEST_CRASH=segv|abort forces a crash in the first mission" OFF)
if(APPLE)
	# the macOS sender uses NSURLSession (Foundation, a system framework SDL already loads)
	enable_language(OBJCXX)
endif()

set(CMAKE_CXX_STANDARD 14)

set(SOURCES
	3ds.cpp
	ade.cpp
	aiinfluence.cpp
	aituning.cpp
	area.cpp
	amesh.cpp
	bitmap.cpp
	base.cpp
	bmpAnm.cpp
	button.cpp
	crc32.cpp
	def_parser.cpp
	embed.cpp
	env.cpp
	fmtlib/format.cc
	font.cpp
	gui/root.cpp
	gui/uabutton.cpp
	gui/uacommon.cpp
	gui/uaempty.cpp
	gui/uamsgbox.cpp
	gui/uascroll.cpp
	gui/uawindow.cpp
	gui/widget.cpp
	idev.cpp
	ilbm.cpp
	image.cpp
	ini.cpp
	itimer.cpp
	iwimp.cpp
	log.cpp
	loaders.cpp
	locale/default.cpp
	locale/locale.cpp
	locale/builtin.cpp
	locale/lang_de.cpp
	locale/lang_fr.cpp
	locale/lang_ru.cpp
	locale/lang_ja.cpp
	lstvw.cpp
	main.cpp
	IFFile.cpp
	network.cpp
	netlib/client.cpp
	netlib/client_threads.cpp
	netlib/netsecure.cpp
	netlib/single.cpp
	netlib/single_threads.cpp
	netlib/udpio.cpp
	netlib/zndNet.cpp
	nucleas.cpp
	obj3d.cpp
	particle.cpp
	cinema_page.cpp
	look_logic.cpp
	look_snapshot.cpp
	look_switch.cpp
	newcomer.cpp
	newcomer_logic.cpp
	pad_page.cpp
	pad_remap.cpp
	key_layout.cpp
	dev_input.cpp
	soak_aid.cpp
	pad_script.cpp
	joy_bind.cpp
	joy_devices.cpp
	joy_script.cpp
	stick_page.cpp
	shell_panel.cpp
	campaign_ui.cpp
	pause_menu.cpp
	report_box.cpp
	report_logic.cpp
	report_list.cpp
	profile_patch.cpp
	import_page.cpp
	save_import.cpp
	save_safety.cpp
	folder_pick.cpp
	tex_cleanup.cpp
	usage_stats.cpp
	usage_stats_crash.cpp
	usage_stats_platform.cpp
	order_queue.cpp
	order_queue_parse.cpp
	remote_orders.cpp
	remote_orders_codec.cpp
	shared_play.cpp
	coop_control.cpp
	coop_flow_engine.cpp
	coop_manifest_engine.cpp
	coop_difficulty_engine.cpp
	station_flight_engine.cpp
	station_turn_engine.cpp
	coop_save_engine.cpp
	coop_tactical.cpp
	coop_targets.cpp
	coop_marks.cpp
	coop_ping.cpp
	coop_map.cpp
	coop_chat.cpp
	coop_combat.cpp
	coop_diag.cpp
	join_run_engine.cpp
	join_link.cpp
	clip_quiet.cpp
	kill_credit.cpp
	kill_credit_engine.cpp
	coop_report.cpp
	coop_report_text.cpp
	coop_awards.cpp
	code_mask.cpp
	relations.cpp
	skirmish.cpp
	skirmish_config.cpp
	skirmish_setup.cpp
	skirmish_page.cpp
	coop_page.cpp
	net_helper_game.cpp
	net_punch.cpp
	meet_client.cpp
	lan_find_net.cpp
	local6.cpp
	teammate_link.cpp
	teammate_proto.cpp
	rsrc.cpp
	sample.cpp
	skeleton.cpp
	sklt.cpp
	system/fsmgr.cpp
	system/gfx.cpp
	system/ground.cpp
	system/gfx_glow.cpp
	system/atmos.cpp
	system/atmos_gl.cpp
	system/atmos_winmask.cpp
	system/perf.cpp
	system/glfuncs.cpp
	system/inivals.cpp
	system/inpt.cpp
	system/luascript.cpp
	system/movie.cpp
	system/radio.cpp
	system/sound.cpp
	system/stdshdr.cpp
	system/shadows.cpp
	system/system.cpp
	system/display_native.cpp
	system/tform.cpp
	utils.cpp
	wav.cpp
	windp.cpp
	winp.cpp
	wintimer.cpp
	world/analyzer.cpp
	world/luaevents.cpp
	world/parsers.cpp
	world/nparticle.cpp
	world/protos.cpp
	world/saveparsers.cpp
	world/tools.cpp
	wrapal.cpp
	yw.cpp
	yw_brif.cpp
	yw_funcs.cpp
	reforge.cpp
	reforge_fx.cpp
	reforge_sky.cpp
	reforge_trails.cpp
	reforge_marks.cpp
	gfxsettings.cpp
	gfx_look.cpp
	app_restart.cpp
	game_clock.cpp
	test_probes.cpp
	flyer_watch.cpp
	station_log.cpp
	test_reliability.cpp
	flyer_recovery.cpp
	yw_func2.cpp
	yw_game.cpp
	yw_game_ui.cpp
	yw_net.cpp
	yw_save.cpp
	ypabact.cpp
	ypacar.cpp
	ypaflyer.cpp
	ypagun.cpp
	ypamissile.cpp
	yparobo.cpp
	ypatank.cpp
	ypaufo.cpp
)

# VR module (src/vr): built for the Quest app (Android) only by default. Desktop builds
# leave it out (the flat game); -DUA_VR=ON adds it for the desktop simulator (runtime
# switch UA_VR=sim).
if(ANDROID)
	option(UA_VR "Build the VR module (runtime switch UA_VR=sim on the desktop)" ON)
else()
	option(UA_VR "Build the VR module (runtime switch UA_VR=sim on the desktop)" OFF)
endif()
if(UA_VR)
	list(APPEND SOURCES vr/vr_engine.cpp vr/vr_comfort.cpp vr/vr_gl.cpp vr/vr_sim.cpp vr/vr_aim.cpp vr/vr_overlay.cpp vr/vr_command.cpp vr/vr_table.cpp vr/vr_field.cpp vr/vr_sites.cpp vr/vr_bridge.cpp vr/vr_station.cpp vr/vr_cockpit.cpp vr/vr_controls.cpp vr/vr_radio.cpp vr/vr_panels.cpp)
endif()


# Quest / GLES:
#  * ANDROID (NDK toolchain): builds libuavr.so for the NativeActivity shell in
#    ../platform/quest (OpenXR backend, EGL from the shell, GLES 3.2, static
#    deps from UAVR_PREFIX, FMV stubbed).
#  * UA_GLES=ON on the Mac: the same GLES renderer path on ANGLE (Metal), to
#    catch GLES shader/API errors without a headset (tools/vr/build_angle.sh).
option(UA_GLES "Build the GLES 3.x renderer path" OFF)
set(UA_TARGET UA_source)

if(ANDROID)
	set(UA_GLES ON)
	set(UA_TARGET uavr)
	set(UAVR_PREFIX "" CACHE PATH "Static Android deps (platform/quest/deps/build_deps.sh)")
	set(OPENXR_AAR_DIR "" CACHE PATH "Extracted openxr_loader_for_android AAR")
	set(QUEST_DIR ${CMAKE_CURRENT_SOURCE_DIR}/../platform/quest)

	list(REMOVE_ITEM SOURCES system/movie.cpp)
	# the Quest keeps the 1998 single-device joystick path (src/winp.cpp): no stick / throttle manager
	list(REMOVE_ITEM SOURCES joy_bind.cpp joy_devices.cpp joy_script.cpp stick_page.cpp)
	list(APPEND SOURCES system/movie_stub.cpp vr/vr_openxr.cpp
		${QUEST_DIR}/src/platform/android/egl_context.cpp
		${QUEST_DIR}/src/platform/android/ua_main_android.cpp
		${QUEST_DIR}/src/platform/xr/xr_platform.cpp
		${QUEST_DIR}/src/platform/xr/xr_input.cpp
		${QUEST_DIR}/src/platform/xr/frame_stats.cpp
		${QUEST_DIR}/src/setup/setup_core.cpp
		${QUEST_DIR}/src/setup/setup_flow.cpp
		${ANDROID_NDK}/sources/android/native_app_glue/android_native_app_glue.c)

	add_library(${UA_TARGET} SHARED ${SOURCES})

	add_library(openxr_loader SHARED IMPORTED)
	set_target_properties(openxr_loader PROPERTIES
		IMPORTED_LOCATION "${OPENXR_AAR_DIR}/prefab/modules/openxr_loader/libs/android.${ANDROID_ABI}/libopenxr_loader.so"
		INTERFACE_INCLUDE_DIRECTORIES "${OPENXR_AAR_DIR}/prefab/modules/headers/include")

	target_include_directories(${UA_TARGET} PUBLIC
		${PROJECT_SOURCE_DIR}
		${QUEST_DIR}/src
		${UAVR_PREFIX}/include
		${ANDROID_NDK}/sources/android/native_app_glue)
	set(UAVR_APP_VERSION "0.9.2" CACHE STRING "App version shown on the start screens")
	target_compile_definitions(${UA_TARGET} PUBLIC UA_NO_FMV=1 AL_LIBTYPE_STATIC=1 UAVR_APP_VERSION="${UAVR_APP_VERSION}"
		# SDL's message box needs SDLActivity (JNI); the shell logs instead.
		SDL_ShowSimpleMessageBox=UA_ShowSimpleMessageBox)
	# Some engine sources still use non-standard VLA / narrowing idioms GCC/Apple
	# clang accept; keep the NDK clang quiet about them, not about real errors.
	target_compile_options(${UA_TARGET} PRIVATE -Wno-c++11-narrowing -Wno-vla-cxx-extension
		-Wno-deprecated-declarations -Wno-format-security)
	set(P ${UAVR_PREFIX}/lib)
	target_link_libraries(${UA_TARGET}
		${P}/libSDL2_image.a ${P}/libSDL2_ttf.a ${P}/libfreetype.a ${P}/libSDL2_net.a ${P}/libSDL2.a
		${P}/libvorbisfile.a ${P}/libvorbis.a ${P}/libogg.a ${P}/libopenal.a ${P}/liblua.a
		openxr_loader android log EGL GLESv3 GLESv1_CM OpenSLES z m dl) # GLESv1_CM: SDL2s unused GLES1 renderer
	# Keep ANativeActivity_onCreate (from the glue) exported; 16 KB pages.
	target_link_options(${UA_TARGET} PRIVATE -u ANativeActivity_onCreate -Wl,-z,max-page-size=16384)
else()
find_package(PkgConfig REQUIRED)

pkg_search_module(SDL2 REQUIRED sdl2)
link_directories(${SDL2_LIBRARY_DIRS})

pkg_search_module(SDL2_IMAGE REQUIRED SDL2_image)
link_directories(${SDL2_IMAGE_LIBRARY_DIRS})

pkg_search_module(SDL2_TTF REQUIRED SDL2_ttf)
link_directories(${SDL2_TTF_LIBRARY_DIRS})

pkg_search_module(SDL2_NET REQUIRED SDL2_net)
link_directories(${SDL2_NET_LIBRARY_DIRS})

pkg_search_module(VORBISFILE REQUIRED vorbisfile)
link_directories(${VORBISFILE_LIBRARY_DIRS})

#find_package(FFmpeg REQUIRED avformat avcodec avutil swscale swresample OPTIONAL avresample)
find_package(FFmpeg REQUIRED)

find_package(OpenGL REQUIRED)

find_package(OpenAL REQUIRED)

find_package(Lua REQUIRED)


if (${CMAKE_SYSTEM_NAME} MATCHES "Windows")
    enable_language("RC")
    # icon + version information + application manifest; the version is the desktop PortVersion (the last one in version.h)
    file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/version.h" _ua_ver_lines REGEX "PortVersion *= *\"[0-9.]+\"")
    list(GET _ua_ver_lines -1 _ua_ver_line)
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/version.h")
    string(REGEX REPLACE ".*PortVersion *= *\"([0-9.]+)\".*" "\\1" UA_RC_VERSION "${_ua_ver_line}")
    string(REPLACE "." ";" _ua_ver_parts "${UA_RC_VERSION}")
    list(APPEND _ua_ver_parts 0 0 0 0)
    list(SUBLIST _ua_ver_parts 0 4 _ua_ver_parts)
    string(REPLACE ";" "," UA_RC_VERSION_COMMA "${_ua_ver_parts}")
    string(REPLACE ";" "." UA_RC_VERSION_DOT4 "${_ua_ver_parts}")
    set(UA_RC_ICON "${CMAKE_CURRENT_SOURCE_DIR}/../svg/icon/icon.ico")
    set(UA_RC_MANIFEST "${CMAKE_CURRENT_BINARY_DIR}/ua-engine.manifest")
    configure_file("${CMAKE_CURRENT_SOURCE_DIR}/win32/engine.manifest.in" "${UA_RC_MANIFEST}" @ONLY)
    configure_file("${CMAKE_CURRENT_SOURCE_DIR}/win32/engine.rc.in" "${CMAKE_CURRENT_BINARY_DIR}/ua-engine.rc" @ONLY)
    set (WIN32_RESOURCES "${CMAKE_CURRENT_BINARY_DIR}/ua-engine.rc")
    set_source_files_properties("${WIN32_RESOURCES}" PROPERTIES OBJECT_DEPENDS "${UA_RC_MANIFEST};${UA_RC_ICON}")
endif()


if (WIN32)
  add_executable(${UA_TARGET} WIN32
                       ${SOURCES}
                       ${WIN32_RESOURCES}
                )
else()
  add_executable(${UA_TARGET} ${SOURCES})
endif()




target_link_libraries(${UA_TARGET} ${SDL2_LIBRARIES}
							 ${SDL2_IMAGE_LIBRARIES}
							 ${SDL2_TTF_LIBRARIES}
							 ${SDL2_NET_LIBRARIES}
							 ${OPENGL_LIBRARIES}
							 ${VORBISFILE_LIBRARIES}
							 ${OPENAL_LIBRARY}
							 ${LUA_LIBRARIES}
							 FFmpeg::avcodec
							 FFmpeg::avformat
							 FFmpeg::avutil
							 FFmpeg::swscale
							 FFmpeg::swresample)

target_include_directories(${UA_TARGET} PUBLIC
										${PROJECT_SOURCE_DIR} 
										${SDL2_INCLUDE_DIRS} 
										${SDL2_IMAGE_INCLUDE_DIRS} 
										${SDL2_TTF_INCLUDE_DIRS}
										${SDL2_NET_INCLUDE_DIRS}
										${OpenGL_INCLUDE_DIR}
										${VORBISFILE_INCLUDE_DIRS}
										${OPENAL_INCLUDE_DIR}
										${LUA_INCLUDE_DIR})

endif()

# The co-op host's router port forwarding (src/net_helper.h): UPnP with the home link's gateway. The engine's own code
# searches and talks to the router (net_helper_net.cpp, net_helper_upnp.cpp); miniupnpc 2.3.3 (BSD-3-Clause, kept
# unchanged in third_party/miniupnpc) supplies the small XML parser the helper reads the router's XML with. Built into the engine on every desktop platform (no
# download, no system package). The Quest app leaves it out: its lobby row then says the helper is not in this build.
if(ANDROID)
	option(UA_UPNP "Co-op host: router port forwarding over UPnP" OFF)
else()
	option(UA_UPNP "Co-op host: router port forwarding over UPnP" ON)
endif()
# Joining without router setup (src/net_punch.cpp): the STUN servers' names are looked up with the system's resolver
# ... and this computer's IPv6 addresses for the invite code are read from the adapter list (src/local6.cpp)
if(WIN32)
	target_link_libraries(${UA_TARGET} ws2_32 iphlpapi)
endif()
if(UA_UPNP)
	set(_ua_mu ${CMAKE_CURRENT_SOURCE_DIR}/third_party/miniupnpc)
	enable_language(C)
	add_library(ua_miniupnpc STATIC ${_ua_mu}/src/minixml.c)
	target_include_directories(ua_miniupnpc PUBLIC ${_ua_mu}/src)
	set_target_properties(ua_miniupnpc PROPERTIES C_STANDARD 99 POSITION_INDEPENDENT_CODE ON)
	target_sources(${UA_TARGET} PRIVATE net_helper_upnp.cpp net_helper_net.cpp)
	target_compile_definitions(${UA_TARGET} PRIVATE UA_UPNP=1)
	target_link_libraries(${UA_TARGET} ua_miniupnpc)
	if(WIN32)
		target_link_libraries(${UA_TARGET} ws2_32 iphlpapi)
	endif()
endif()

if(UA_GLES)
	target_compile_definitions(${UA_TARGET} PUBLIC UA_GLES=1)
endif()

if(UA_GLES AND NOT ANDROID)
	# Mac ANGLE test build: GLES headers (copied from the NDK sysroot, GLES2/3
	# + KHR only) and ANGLE's libEGL/libGLESv2 instead of OpenGL.framework.
	set(UA_GLES_HEADERS "" CACHE PATH "Directory with GLES2/ GLES3/ KHR/ headers")
	set(UA_ANGLE_DIR "" CACHE PATH "Directory with ANGLE libEGL.dylib + libGLESv2.dylib")
	target_include_directories(${UA_TARGET} BEFORE PUBLIC ${UA_GLES_HEADERS})
	get_target_property(_ua_libs ${UA_TARGET} LINK_LIBRARIES)
	list(FILTER _ua_libs EXCLUDE REGEX "OpenGL")
	set_property(TARGET ${UA_TARGET} PROPERTY LINK_LIBRARIES ${_ua_libs})
	target_link_libraries(${UA_TARGET} ${UA_ANGLE_DIR}/libGLESv2.dylib ${UA_ANGLE_DIR}/libEGL.dylib)
	set_target_properties(${UA_TARGET} PROPERTIES BUILD_RPATH ${UA_ANGLE_DIR})
endif()

if(UA_VR)
	target_compile_definitions(${UA_TARGET} PUBLIC UA_VR_ENABLED=1)
endif()

# UA_VR_PREVIEW: VR MODE defaults to COMMAND DECK (the release Quest app sets it).
option(UA_VR_PREVIEW "VR build whose default VR MODE is COMMAND DECK" OFF)
if(UA_VR AND UA_VR_PREVIEW)
	target_compile_definitions(${UA_TARGET} PUBLIC UA_VR_PREVIEW=1)
endif()
option(UA_VR_NEWLOOK "VR build with the New Look graphics (preset VR, LOOK row in the pause settings)" OFF)
if(UA_VR AND UA_VR_NEWLOOK)
	target_compile_definitions(${UA_TARGET} PUBLIC UA_VR_NEWLOOK=1)
endif()

option(UA_DESKTOP_O0 "Desktop: build the engine at -O0 (the flags before 0.8.5)" OFF)
if(CMAKE_BUILD_TYPE MATCHES [dD][eE][bB][uU][gG])
   target_compile_options(${UA_TARGET} PUBLIC "-g" "-O0")
   
   if(NOT WIN32)
      target_compile_options(${UA_TARGET} PUBLIC "-fsanitize=address")
      target_link_libraries(${UA_TARGET} "-fsanitize=address")
   endif()
elseif(ANDROID AND NOT CMAKE_BUILD_TYPE STREQUAL "")
	# Quest: Release / RelWithDebInfo / MinSizeRel honour CMake's per-config flags (-O3 / -O2 -g / -Os);
	# the headset needs the optimiser for its frame budget.
elseif(NOT CMAKE_BUILD_TYPE STREQUAL "" AND NOT UA_DESKTOP_O0)
	# Desktop release builds (Mac, Windows, Linux): optimised, like the Quest. Until 0.8.4 the
	# desktop appended "-g -O0" here. The engine is 1998-derived code, so the optimiser must not
	# assume what that code never promised:
	#   -fno-strict-aliasing  the loaders and the renderer reinterpret buffers through other types
	#   -fwrapv               signed overflow wraps, as it did at -O0 (timers, hashes, packed maths)
	# _GLIBCXX_ASSERTIONS: GCC's libstdc++ enables its bounds checks only at -O0; the Windows build
	# keeps them, so an out-of-range index still ends in a crash report instead of silent corruption.
	# UA_DESKTOP_O0=ON restores the old -O0 build for debugging.
	target_compile_options(${UA_TARGET} PUBLIC "-g" "-O2" "-fno-strict-aliasing" "-fwrapv")
	if(WIN32)
		target_compile_definitions(${UA_TARGET} PUBLIC _GLIBCXX_ASSERTIONS=1)
	endif()
else()
	# No build type (or UA_DESKTOP_O0): the engine's historical flags.
	target_compile_options(${UA_TARGET} PUBLIC "-g" "-O0")
endif()

# Reforge atmos night windows: the window detector runs at level load on night maps; this
# pure-CPU file is always built at -O2 (~45 ms -> ~6 ms per trim at -O0). Last -O wins on clang.
set_source_files_properties(system/atmos_winmask.cpp PROPERTIES COMPILE_OPTIONS "-O2")

# anonymous usage stats: platform parts (system libraries only)
if(APPLE)
	target_sources(${UA_TARGET} PRIVATE usage_stats_net_apple.mm)
	target_link_libraries(${UA_TARGET} "-framework Foundation")
	# Import saves: the folder window (NSOpenPanel)
	target_sources(${UA_TARGET} PRIVATE folder_pick_apple.mm)
	# the join page's invite offer: whether a clipboard read would ask the player (NSPasteboard accessBehavior)
	target_sources(${UA_TARGET} PRIVATE clip_quiet_apple.mm)
	target_link_libraries(${UA_TARGET} "-framework AppKit")
	# the resolution list's native entry: the panel's own mode (system/display_native.cpp); the screens' names
	# (system/display_apple.mm)
	target_link_libraries(${UA_TARGET} "-framework CoreGraphics")
	target_sources(${UA_TARGET} PRIVATE system/display_apple.mm)
elseif(WIN32)
	target_link_libraries(${UA_TARGET} winhttp bcrypt shell32 ole32) # shell32/ole32: the Pictures folder (look switch compare shots)
	target_link_libraries(${UA_TARGET} uuid) # Import saves: the folder dialog (IFileOpenDialog)
endif()
target_compile_definitions(${UA_TARGET} PRIVATE UA_BUILD_ID="${UA_BUILD_ID}" UA_RELEASE_LABEL="${UA_RELEASE_LABEL}")
option(UA_MEET_LIVE "Enable short invites through the public meeting service" OFF)
if(UA_MEET_LIVE AND NOT UA_TEST_HOOKS)
    target_compile_definitions(${UA_TARGET} PRIVATE UA_MEET_LIVE=1)
endif()
if(UA_TEST_HOOKS)
	target_compile_definitions(${UA_TARGET} PRIVATE UA_TEST_HOOKS=1)
endif()
