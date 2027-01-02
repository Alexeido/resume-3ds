# Runs inside the container (see build.sh).
.DEFAULT_GOAL := all
# Shown in the app's settings and stored in the .cia. Release tags are v$(VERSION).
VERSION := 0.5.7
# Where the app looks for new versions.
REPO    := Alexeido/resume-3ds
# Certificates are never checked against a date before this one (common/net.c): 2026-12-30. It is fixed, and
# not the date of the build, so that the modules come out the same when their code hasn't changed: that is how
# the app knows that an update doesn't need a reboot. Move it forward only when the module changes anyway.
BUILD_TIME := 1798588800
DKA   := /opt/devkitpro/devkitARM/bin/arm-none-eabi-
CTRU  := /opt/devkitpro/libctru
TOOLS := /opt/devkitpro/tools/bin
ARCH  := -march=armv6k -mtune=mpcore -mfloat-abi=hard -mtp=soft
CF    := -std=gnu11 -Wall -Wextra -O2 -g -mword-relocations -ffunction-sections -fdata-sections \
         $(ARCH) -D__3DS__ -DBUILD_TIME=$(BUILD_TIME)u -Icommon -I$(CTRU)/include
LD3   := -specs=3dsx.specs $(ARCH) -Wl,--gc-sections -L$(CTRU)/lib
B     := build
# The Luma that each pm is built from. Which versions each one is good for: common/luma_versions.h.
LUMAS := 13.4 13.5
LUMA_COMMIT_13.4 := b3282131c4c091cfa9a57d59c1b6fc67f08a3a3f
LUMA_COMMIT_13.5 := a50bf165f04f91c1bcf8a9384f773d4855cf50e1

CORE  := common/savesync.c common/folder.c common/sha256.c common/pack.c common/proto.c common/http.c common/net.c common/github.c common/luma.c common/engine.c common/state.c

# TLS. Only what common/net.c uses gets linked.
BEAR        := $(B)/bearssl-0.6
BEAR_SHA256 := 6705bba1714961b41a728dfc5debbe348d2966c117649392f8c8139efc83ff14
BEAR_3DS    := -I$(BEAR)/inc $(B)/bear_3ds.a
HDRS  := $(wildcard common/*.h)
# QR code reading. Only for the app (app/source/scan.c) and tests/qr_read.c.
QUIRC        := $(B)/quirc-1.2
QUIRC_SHA256 := 73c12ea33d337ec38fb81218c7674f57dba7ec0570bddd5c7f7a977c0deb64c5
QUIRC_SRC    := $(addprefix $(QUIRC)/lib/,quirc.c decode.c identify.c version_db.c)
QUIRC_OPT    := -I$(QUIRC)/lib -DQUIRC_FLOAT_TYPE=float -DQUIRC_USE_TGMATH -w -O2
# JPEG decoding, for the icons of app/source/icondb.c.
STB        := $(B)/stb
STB_COMMIT := 1da9ade1e66195252114f5da497f244704a6c58d
STB_SHA256 := dfc2aadda6295f67f677587773f25e5bf8c8ad427ed0db7c518525c91e72e020
# Music (app/source/music.c). It comes with devkitPro.
OGG    := -I/opt/devkitpro/portlibs/3ds/include
OGG_LD := -L/opt/devkitpro/portlibs/3ds/lib -lvorbisidec -logg
# Same order as Icon in app/source/ui.h.
UI_ART := dot cloud check warn up down star clock gear sync undo server link power game spin bell console pin calendar qr pen logo note puff buddy buddy2 buddy3 globe sound light done $(addprefix 13/,a b x y l r zl zr) \
          6/dot 16/dot 20/dot 26/dot 36/clock 64/qr \
          $(addprefix 16/,cloud check warn up down star clock gear sync undo server link power game bell console pin calendar qr pen note globe sound light) $(addprefix 12/,cloud check warn up down sync power)
UI_PNG := $(UI_ART:%=app/art/ui/%.png)
APP_SRC := $(wildcard app/source/*.c) app/source/luma_svc.s \
           common/savesync.c common/folder.c common/state.c common/proto.c common/http.c common/net.c common/github.c common/luma.c common/github_app.c common/sha256.c common/rand_3ds.c common/savetime_3ds.c common/light.c common/tz.c

include github.mk
.PHONY: all clean test test-common test-gate test-sync test-github test-qr test-unused test-lang test-pm emu
all: $(B)/Resume.3dsx $(B)/Resume.cia

$(B)/romfs:
	mkdir -p $@

$(B)/savesync.elf: sysmodule/source/main.c sysmodule/source/plat_3ds.c common/rand_3ds.c common/savetime_3ds.c common/light.c $(CORE) $(HDRS) sysmodule/source/gate.h $(B)/newslang.h $(B)/bear_3ds.a
	$(DKA)gcc $(CF) -I$(B) $(filter %.c,$^) $(BEAR_3DS) $(LD3) -lctru -o $@

# No -nocodepadding: Luma's loader puts each section on its own page and needs the padding.
# (pm does use it: that one is loaded at boot, like Luma's own modules.)
$(B)/romfs/savesync.cxi: $(B)/savesync.elf sysmodule/savesync.rsf
	$(TOOLS)/makerom -f ncch -rsf sysmodule/savesync.rsf -elf $< -o $@

$(B)/clock.elf: clock/main.c common/tz.c $(HDRS) | $(B)/romfs
	$(DKA)gcc $(CF) $(filter %.c,$^) $(LD3) -lctru -o $@

$(B)/romfs/clock.cxi: $(B)/clock.elf clock/clock.rsf
	$(TOOLS)/makerom -f ncch -rsf clock/clock.rsf -elf $< -o $@

# One pm for each of them: the patch is the same, and luma-pm/resume.c is added to it.
$(B)/luma-%/.ok: luma-pm/autostart.patch | $(B)/romfs
	rm -rf $(@D)
	git clone -q --depth 1 -b v$* https://github.com/LumaTeam/Luma3DS $(@D)
	test "$$(git -C $(@D) rev-parse HEAD)" = "$(LUMA_COMMIT_$*)"
	test $* != $(lastword $(LUMAS)) || grep -q "$$(git -C $(@D) rev-parse HEAD:sysmodules/pm)" common/luma_versions.h
	git -C $(@D) apply $(CURDIR)/luma-pm/autostart.patch
	sed -i 's/SAVESYNC-PM[0-9]*/SAVESYNC-PM$(subst .,0,$*)/' $(@D)/sysmodules/pm/pm.rsf
	touch $@

$(B)/romfs/pm-%.cxi: $(B)/luma-%/.ok luma-pm/resume.c luma-pm/resume.h common/luma_versions.h
	cp luma-pm/resume.c luma-pm/resume.h common/luma_versions.h $(B)/luma-$*/sysmodules/pm/source/
	echo "#define RESUME_PM $(subst .,0,$*)" > $(B)/luma-$*/sysmodules/pm/source/resume_pm.h
	$(MAKE) -C $(B)/luma-$*/sysmodules/pm
	cp $(B)/luma-$*/sysmodules/pm/pm.cxi $@
.PRECIOUS: $(B)/luma-%/.ok

$(B)/romfs/ui.t3x: $(UI_PNG) | $(B)/romfs
	$(TOOLS)/tex3ds --atlas --border transparent -f rgba8 -z auto -o $@ $(UI_PNG)

# Thumbnails in one sheet, in designs.h order; the big pictures, one by one.
DESIGNS := $(shell sed -n 's/^    {[0-9], "\([^"]*\)".*/\1/p' app/source/designs.h)
$(B)/romfs/consoles.t3x: $(DESIGNS:%=app/art/consoles/mini/%.png) | $(B)/romfs
	$(TOOLS)/tex3ds --atlas --border transparent -f rgba8 -z auto -o $@ $(DESIGNS:%=app/art/consoles/mini/%.png)
PCS := $(sort $(wildcard app/art/pcs/*.png))
$(B)/romfs/pcs.t3x: $(PCS) | $(B)/romfs
	$(TOOLS)/tex3ds --atlas --border transparent -f rgba8 -z auto -o $@ $(PCS)
$(B)/romfs/c/.ok: $(DESIGNS:%=app/art/consoles/big/%.png)
	mkdir -p $(@D)
	for d in $(DESIGNS); do $(TOOLS)/tex3ds -f rgba8 -z auto -o $(@D)/$$d.t3x app/art/consoles/big/$$d.png || exit 1; done
	touch $@

SOUNDS := $(wildcard app/art/sounds/*.wav)
$(B)/romfs/s/.ok: $(SOUNDS)
	mkdir -p $(@D) && cp $(SOUNDS) $(@D)/ && touch $@

$(B)/romfs/m/%.ogg: app/art/music/%.ogg
	mkdir -p $(@D) && cp $< $@

# The emulator is tested with a made-up one (tests/fake_github.py).
$(B)/ghapp.h: app/art/github.py server/qr.py github.mk | $(B)/romfs
	python3 app/art/github.py "$(GH_CLIENT_ID)" "$(GH_APP_SLUG)" "$(GH_OAUTH_ID)" > $@.new && mv $@.new $@
$(B)/emu/ghapp.h: app/art/github.py server/qr.py | $(B)/romfs
	mkdir -p $(@D) && python3 app/art/github.py Iv23prueba resume-prueba Ov23prueba > $@.new && mv $@.new $@

# Changes only when the version does: everything that carries the number is then built again.
$(B)/version.txt: FORCE | $(B)/romfs
	@echo "$(VERSION) $(REPO)" | cmp -s - $@ || echo "$(VERSION) $(REPO)" > $@
.PHONY: FORCE
FORCE:

$(B)/app.elf: $(B)/version.txt $(B)/ghapp.h $(APP_SRC) $(HDRS) $(wildcard app/source/*.h) $(B)/bear_3ds.a $(B)/quirc_3ds.a $(STB)/stb_image.h
	$(DKA)gcc $(CF) -DVERSION='"$(VERSION)"' -DAPP_REPO='"$(REPO)"' $(APP_SRC) -I$(B) -I$(QUIRC)/lib -I$(STB) $(OGG) $(B)/quirc_3ds.a $(BEAR_3DS) $(LD3) $(OGG_LD) -lcitro2d -lcitro3d -lctru -lm -o $@

# Which games have a public icon.
$(B)/romfs/icondb.bin: app/icondb.txt app/art/icondb.py | $(B)/romfs
	python3 -B app/art/icondb.py build $@

# The languages (app/lang): a table for each in the app, and the notifications in the module.
LANGS := $(wildcard app/lang/*.po) app/lang/lang.py
$(B)/romfs/lang/.ok: $(LANGS) $(APP_SRC) common/proto.c sysmodule/source/plat_3ds.c
	python3 app/lang/lang.py build $(@D) && touch $@
$(B)/newslang.h: $(LANGS) sysmodule/source/plat_3ds.c | $(B)/romfs
	python3 app/lang/lang.py module $@

$(B)/app.smdh: app/art/icon.png | $(B)/romfs
	$(TOOLS)/smdhtool --create "Resume" "Resume: Cloud Saves" "Alexeido" $< $@

$(B)/app.bnr: app/art/banner.cgfx app/art/banner.wav | $(B)/romfs
	$(TOOLS)/bannertool makebanner -ci app/art/banner.cgfx -a app/art/banner.wav -o $@

ROMFS := $(B)/romfs/savesync.cxi $(B)/romfs/clock.cxi $(LUMAS:%=$(B)/romfs/pm-%.cxi) $(B)/romfs/ui.t3x $(B)/romfs/consoles.t3x $(B)/romfs/pcs.t3x $(B)/romfs/c/.ok $(B)/romfs/m/1.ogg $(B)/romfs/m/2.ogg $(B)/romfs/s/.ok $(B)/romfs/lang/.ok $(B)/romfs/icondb.bin

$(B)/Resume.3dsx: $(B)/app.elf $(ROMFS) $(B)/app.smdh tests/check_cxi.py
	python3 tests/check_cxi.py $(B)/romfs
	$(TOOLS)/3dsxtool $(B)/app.elf $@ --smdh=$(B)/app.smdh --romfs=$(B)/romfs

$(B)/Resume.cia: $(B)/version.txt $(B)/app.elf $(ROMFS) $(B)/app.smdh $(B)/app.bnr app/app.rsf tests/check_cia.py
	$(TOOLS)/makerom -f cia -target t -exefslogo -major $(word 1,$(subst ., ,$(VERSION))) -minor $(word 2,$(subst ., ,$(VERSION))) -micro $(word 3,$(subst ., ,$(VERSION))) -elf $(B)/app.elf -rsf app/app.rsf -DROMFS=$(B)/romfs -icon $(B)/app.smdh -banner $(B)/app.bnr -o $@
	grep -qF "$(VERSION)" $(B)/app.elf
	python3 tests/check_cia.py $@ $(VERSION) $(B)/romfs

# To test the console layer in an emulator (see tests/test_emu.py).
emu: $(B)/emu_engine.3dsx $(B)/emu_clock.3dsx $(B)/emu_module.3dsx $(B)/emu_app.3dsx
$(B)/emu_app.3dsx: $(B)/version.txt $(B)/emu/ghapp.h $(APP_SRC) $(HDRS) $(wildcard app/source/*.h) $(B)/bear_3ds.a $(B)/quirc_3ds.a $(STB)/stb_image.h $(ROMFS) $(B)/app.smdh
	$(DKA)gcc $(CF) -DSS_EMU -DSS_FPS -DVERSION='"$(VERSION)"' -DAPP_REPO='"$(REPO)"' $(APP_SRC) -I$(B)/emu -I$(QUIRC)/lib -I$(STB) $(OGG) $(B)/quirc_3ds.a $(BEAR_3DS) $(LD3) $(OGG_LD) -lcitro2d -lcitro3d -lctru -lm -o $(B)/emu_app.elf
	$(TOOLS)/3dsxtool $(B)/emu_app.elf $@ --smdh=$(B)/app.smdh --romfs=$(B)/romfs
$(B)/emu_module.3dsx: tests/emu_module.c sysmodule/source/main.c sysmodule/source/plat_3ds.c common/rand_3ds.c common/savetime_3ds.c common/light.c $(CORE) $(HDRS) $(B)/newslang.h $(B)/bear_3ds.a
	$(DKA)gcc $(CF) -I$(B) -DSS_EMU -DSOC_ADDR=0x0A000000 -Isysmodule/source $(filter-out sysmodule/source/main.c,$(filter %.c,$^)) $(BEAR_3DS) $(LD3) -lctru -o $(B)/emu_module.elf
	$(TOOLS)/3dsxtool $(B)/emu_module.elf $@
$(B)/emu_clock.3dsx: clock/main.c common/tz.c $(HDRS)
	$(DKA)gcc $(CF) -DSS_EMU -DSOC_ADDR=0x0A000000 $(filter %.c,$^) $(LD3) -lctru -o $(B)/emu_clock.elf
	$(TOOLS)/3dsxtool $(B)/emu_clock.elf $@
$(B)/emu_engine.3dsx: tests/emu_engine.c sysmodule/source/plat_3ds.c common/rand_3ds.c common/savetime_3ds.c common/light.c $(CORE) $(HDRS) $(B)/newslang.h $(B)/bear_3ds.a
	$(DKA)gcc $(CF) -I$(B) -DSS_EMU -DSOC_ADDR=0x0A000000 -Isysmodule/source $(filter %.c,$^) $(BEAR_3DS) $(LD3) -lctru -o $(B)/emu_engine.elf
	$(TOOLS)/3dsxtool $(B)/emu_engine.elf $@

HOSTCF := -DBUILD_TIME=$(BUILD_TIME)u -std=gnu11 -g -O1 -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=undefined
$(BEAR)/.ok: | $(B)/romfs
	curl -fsSL -o $(B)/bearssl.tar.gz https://www.bearssl.org/bearssl-0.6.tar.gz
	echo "$(BEAR_SHA256)  $(B)/bearssl.tar.gz" | sha256sum -c -
	tar xzf $(B)/bearssl.tar.gz -C $(B)
	touch $@

# $(call bear,compiler,options,target)
define bear
	rm -rf $(B)/$(3).o && mkdir -p $(B)/$(3).o
	cd $(B)/$(3).o && find ../bearssl-0.6/src -name '*.c' | xargs -P 4 -n 16 $(1) $(2) -c -I../bearssl-0.6/inc -I../bearssl-0.6/src
	$(AR) rcs $(B)/$(3) $(B)/$(3).o/*.o
	rm -rf $(B)/$(3).o
endef
$(B)/bear_host.a: $(BEAR)/.ok
	$(call bear,gcc,-O2 -g,bear_host.a)
$(B)/bear_3ds.a: $(BEAR)/.ok
	$(call bear,$(DKA)gcc,-O2 $(ARCH) -mword-relocations -ffunction-sections -fdata-sections -DBR_USE_URANDOM=0 -DBR_USE_UNIX_TIME=0,bear_3ds.a)

$(QUIRC)/.ok: | $(B)/romfs
	curl -fsSL -o $(B)/quirc.tar.gz https://github.com/dlbeer/quirc/archive/refs/tags/v1.2.tar.gz
	echo "$(QUIRC_SHA256)  $(B)/quirc.tar.gz" | sha256sum -c -
	tar xzf $(B)/quirc.tar.gz -C $(B)
	touch $@
$(STB)/stb_image.h: | $(B)/romfs
	mkdir -p $(@D) && curl -fsSL -o $@.new https://raw.githubusercontent.com/nothings/stb/$(STB_COMMIT)/stb_image.h
	echo "$(STB_SHA256)  $@.new" | sha256sum -c -
	mv $@.new $@
$(B)/quirc_3ds.a: $(QUIRC)/.ok
	rm -rf $@.o && mkdir -p $@.o
	cd $@.o && $(DKA)gcc $(ARCH) -mword-relocations -ffunction-sections $(subst $(B)/,../,$(QUIRC_OPT)) -c $(subst $(B)/,../,$(QUIRC_SRC))
	$(AR) rcs $@ $@.o/*.o
	rm -rf $@.o

# make -j3 test runs them in parallel.
test: test-pm test-common test-gate test-sync test-github test-qr test-unused test-lang
test-lang:
	python3 -B app/lang/lang.py check
	python3 -B .github/labels.py test
test-unused: | $(B)/romfs
	gcc $(HOSTCF) -Itests/mock_sd -Icommon tests/test_unused.c common/savetime_3ds.c common/folder.c -o $(B)/test_unused
	$(B)/test_unused
test-pm: | $(B)/romfs
	for n in 1304 1305; do gcc $(HOSTCF) -DRESUME_PM=$$n -Itests/mock_pm -Icommon -Iluma-pm tests/test_pm.c -o $(B)/test_pm_$$n && $(B)/test_pm_$$n || exit 1; done
test-qr: $(QUIRC)/.ok
	gcc $(QUIRC_OPT) tests/qr_read.c $(QUIRC_SRC) -lm -o $(B)/qr_read
	python3 -B tests/test_qr.py $(B)/qr_read
test-common: $(B)/bear_host.a
	gcc $(HOSTCF) -Icommon -I$(BEAR)/inc tests/test_common.c tests/plat_host.c common/tz.c common/light.c $(CORE) $(B)/bear_host.a -o $(B)/test_common
	$(B)/test_common
	python3 -B tests/test_tz.py $(B)/test_common
test-gate: | $(B)/romfs
	gcc $(HOSTCF) -Wno-unused-function -Wno-format -Itests/mock -Icommon -Isysmodule/source tests/test_gate.c common/savesync.c common/folder.c -o $(B)/test_gate
	$(B)/test_gate
test-sync: $(B)/bear_host.a
	gcc $(HOSTCF) -Icommon -I$(BEAR)/inc tests/simcon.c tests/plat_host.c common/github_app.c $(CORE) $(B)/bear_host.a -o $(B)/simcon
	python3 -B tests/test_sync.py $(B)/simcon
# Against a fake GitHub (tests/fake_github.py).
test-github: $(B)/bear_host.a $(STB)/stb_image.h $(B)/romfs/icondb.bin
	gcc $(HOSTCF) -DICONDB -DVERSION='"0.9.9"' -DAPP_REPO='"ana/resume"' -Icommon -Itests/mock_sd -I$(BEAR)/inc -I$(STB) tests/simcon.c app/source/icondb.c app/source/report.c app/source/update.c tests/plat_host.c common/github_app.c $(CORE) $(B)/bear_host.a -lm -o $(B)/simcon_gh
	python3 -B tests/test_github.py $(B)/simcon_gh

clean:
	rm -rf $(B)
