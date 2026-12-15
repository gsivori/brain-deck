# brain-deck: RAM-only Linux for the SHARP Brain PW-H7800 (Sx5).
# Builds on buildbrain's kernel, U-Boot and Buildroot without modifying them.
#
#   make          rootfs -> kernel (with rootfs as initramfs) -> dtb -> out/
#   make rootfs   Buildroot userland only
#
# Over the USB link (Brain at $(BRAIN)):
#   make ssh-key    once: create keys/deck and authorize it on the Brain
#   make deploy     build, install out/* on the SD boot partition, reboot
#   make settime    set the Brain's clock + RTC and time zone from the Mac
#   make grow-data  back up /data to backup/, then grow it to fill the SD card
#   make games      download tools/games.list into games/, copy to /data/games
#   make uboot         build U-Boot (pwsh5 + uboot/patches/) as out/edsh5exe.bin
#   make deploy-uboot  install it on the SD card (old one kept as .prev), reboot

BB  := $(CURDIR)/buildbrain
OUT := $(CURDIR)/out

DOCKER = docker run --rm --platform linux/amd64 \
	-v $(BB):/work -v $(CURDIR):/deck \
	-v buildbrain-buildroot-output:/work/buildroot_output -w /work
KMAKE = make -C linux-brain ARCH=arm CROSS_COMPILE=arm-linux-gnueabi-
DTS_INC = -I linux-brain/arch/arm/boot/dts -I linux-brain/scripts/dtc/include-prefixes

# The USB link (10.42.0.1, or the Internet Sharing address while sharing is
# on), else Wi-Fi ("brain-deck" on the LAN): tools/brain-addr.sh. Looked up
# once, and only by targets that use it (it can take a few seconds).
ifndef BRAIN
BRAIN = $(eval BRAIN := root@$(shell tools/brain-addr.sh))$(BRAIN)
endif
# This Mac on the LAN, for the Brain's "computer" over Wi-Fi (udhcpc-wlan0.sh).
COMPUTER_INFO = tools/computer.sh | $(SSH) $(BRAIN) 'cat > /data/.deck/computer'
# Project-local key and known_hosts: nothing in ~/.ssh is used or changed.
# Password logins are off on the Brain: without an authorized keys/deck, add
# keys/deck.pub over the serial console (README, Connect over USB).
# Over Wi-Fi a connect now and then times out (2026-11-20): try 3 times.
SSH = ssh -i keys/deck -o UserKnownHostsFile=keys/known_hosts \
	-o StrictHostKeyChecking=accept-new -o ConnectTimeout=10 \
	-o ConnectionAttempts=3

# Per-machine settings kept out of git (e.g. TTRPG_SRC, DMG_PDF, BRAIN).
-include local.mk

.PHONY: all rootfs kernel dtb clean deploy settime grow-data ssh-key games uboot deploy-uboot ttrpg
all: kernel dtb
	mkdir -p $(OUT)
	cp $(BB)/linux-brain/arch/arm/boot/zImage $(OUT)/zImage-deck
	cp boot/uEnv.txt $(OUT)/
	ls -la $(OUT)

rootfs:
	chmod +x rootfs/post-build.sh rootfs/overlay/etc/init.d/S*
	$(DOCKER) buildbrain-buildroot:local sh -ec '\
		cat buildroot/configs/brain_imx28_defconfig /deck/rootfs/buildroot.config \
			> buildroot_output/deck_defconfig; \
		make -C buildroot O=/work/buildroot_output BR2_EXTERNAL=/deck/br2-external \
			defconfig BR2_DEFCONFIG=/work/buildroot_output/deck_defconfig >/dev/null; \
		make -C buildroot O=/work/buildroot_output deck-launcher-dirclean; \
		make -C buildroot O=/work/buildroot_output; \
		ls -la buildroot_output/images/rootfs.cpio; \
		rm -rf /deck/out/extras; mkdir -p /deck/out; \
		cp -a buildroot_output/images/extras /deck/out/ 2>/dev/null || true'

kernel: rootfs
	$(DOCKER) -e ARCH=arm buildbrain-builder:local sh -ec '\
		for p in /deck/kernel/patches/*.patch; do \
			patch -d linux-brain -p1 -R -s -f --dry-run < $$p >/dev/null 2>&1 || \
				{ echo "applying $$(basename $$p)"; patch -d linux-brain -p1 -N -s < $$p; }; \
		done; \
		cd linux-brain; \
		scripts/kconfig/merge_config.sh -m arch/arm/configs/brain_defconfig /deck/kernel/deck.config >/dev/null; \
		cd ..; $(KMAKE) olddefconfig >/dev/null; \
		/deck/kernel/check-config.sh /deck/kernel/deck.config linux-brain/.config; \
		$(KMAKE) -j$$(nproc) zImage dtbs; \
		$(KMAKE) -j$$(nproc) modules; \
		rm -rf /deck/out/kmod; \
		$(KMAKE) INSTALL_MOD_PATH=/deck/out/kmod INSTALL_MOD_STRIP=1 modules_install >/dev/null; \
		rm -f /deck/out/kmod/lib/modules/*/build /deck/out/kmod/lib/modules/*/source; \
		$(KMAKE) M=/deck/kernel/modules/brain-bu26154 modules'
	mkdir -p $(OUT)
	cp kernel/modules/brain-bu26154/brain-bu26154.ko $(OUT)/

dtb:
	mkdir -p $(OUT)
	$(DOCKER) buildbrain-builder:local sh -ec '\
		for d in imx28-pwsh5-deck imx28-pwsh5-deck-otg; do \
			cpp -nostdinc $(DTS_INC) -undef -D__DTS__ -x assembler-with-cpp \
				/deck/kernel/$$d.dts \
			| linux-brain/scripts/dtc/dtc -q -I dts -O dtb -o /deck/out/$$d.dtb -; \
		done'

# U-Boot as Brainux's CI builds it (pwsh5_defconfig, wrapped into the NK.bin
# that the stock bootloader runs from the SD card as edsh5exe.bin), plus our
# patches. Backup of the original: backup/uboot-*/.
uboot:
	mkdir -p $(OUT)
	$(DOCKER) buildbrain-builder:local sh -ec '\
		for p in /deck/uboot/patches/*.patch; do \
			[ -e "$$p" ] || continue; \
			patch -d u-boot-brain -p1 -R -s -f --dry-run < $$p >/dev/null 2>&1 || \
				{ echo "applying $$(basename $$p)"; patch -d u-boot-brain -p1 -N -s < $$p; }; \
		done; \
		make nkbin-maker >/dev/null; \
		make udefconfig-sh5 >/dev/null; \
		make ubuild >/dev/null; \
		make nk.bin; \
		mv nk.bin /deck/out/edsh5exe.bin'
	ls -la $(OUT)/edsh5exe.bin

deploy-uboot: uboot
	tar -C $(OUT) -cf - edsh5exe.bin \
		| $(SSH) $(BRAIN) "FILES=edsh5exe.bin; $$(cat tools/boot-install.sh)"

clean:
	rm -rf $(OUT)

ssh-key:
	mkdir -p keys
	[ -f keys/deck ] || ssh-keygen -q -t ed25519 -N '' -C brain-deck -f keys/deck
	$(SSH) $(BRAIN) 'mkdir -p -m 700 /root/.ssh; k=$$(cat); \
		grep -qxF "$$k" /root/.ssh/authorized_keys 2>/dev/null || \
		echo "$$k" >> /root/.ssh/authorized_keys' < keys/deck.pub

deploy: all
	$(COMPUTER_INFO)
	# The codec module lives on /data (the initramfs is built before it).
	$(SSH) $(BRAIN) 'mkdir -p /data/.deck/modules && cat > /data/.deck/modules/brain-bu26154.ko.new && \
		mv /data/.deck/modules/brain-bu26154.ko.new /data/.deck/modules/brain-bu26154.ko' \
		< $(OUT)/brain-bu26154.ko
	# Extras on the SD card (flite): replaced as a whole.
	[ ! -d $(OUT)/extras ] || COPYFILE_DISABLE=1 tar -C $(OUT)/extras --no-xattrs --uid 0 --gid 0 -cf - . | $(SSH) $(BRAIN) \
		'rm -rf /data/.deck/extras.new && mkdir -p /data/.deck/extras.new && \
		 tar -xf - -C /data/.deck/extras.new && rm -rf /data/.deck/extras && \
		 mv /data/.deck/extras.new /data/.deck/extras'
	# In-tree modules (Wi-Fi), /lib/modules on the Brain: replaced as a whole.
	tar -C $(OUT)/kmod/lib/modules -cf - . | $(SSH) $(BRAIN) \
		'rm -rf /data/.deck/kmod.new && mkdir -p /data/.deck/kmod.new && \
		 tar -xf - -C /data/.deck/kmod.new && rm -rf /data/.deck/kmod && \
		 mv /data/.deck/kmod.new /data/.deck/kmod'
	tar -C $(OUT) -cf - zImage-deck imx28-pwsh5-deck.dtb imx28-pwsh5-deck-otg.dtb uEnv.txt \
		| $(SSH) $(BRAIN) "$$(cat tools/boot-install.sh)"

settime:
	tools/settime.sh | $(SSH) $(BRAIN) sh
	$(COMPUTER_INFO)

# Dungeon master's tools data (Games > Dungeon master's tools): monsters, spells and items converted from
# the owner's exported statblocks, and treasure tables from the owner's
# DMG PDF (tools/ttrpg-dmg.py, pypdf in a venv in $(OUT)), personal use:
# never in the image or the repo. Plus ttrpg/tables and ttrpg/sessions (an example
# session): starters already on the Brain are kept, the generated tables replaced.
# Where they are: TTRPG_SRC=<compendium folder> DMG_PDF=<file>, on the command
# line or in local.mk (git-ignored, read below).
ttrpg:
	@[ -n "$(TTRPG_SRC)" ] || { echo "make ttrpg: set TTRPG_SRC (and DMG_PDF), e.g. in local.mk"; exit 1; }
	python3 tools/ttrpg-convert.py "$(TTRPG_SRC)" $(OUT)/ttrpg
	if [ -f "$(DMG_PDF)" ]; then \
		[ -x $(OUT)/pyenv/bin/python ] || { python3 -m venv $(OUT)/pyenv && $(OUT)/pyenv/bin/pip -q install pypdf; }; \
		$(OUT)/pyenv/bin/python tools/ttrpg-dmg.py "$(DMG_PDF)" $(OUT)/ttrpg/items.idx $(OUT)/ttrpg/tables; \
	else echo "No DMG at $(DMG_PDF): no treasure tables (DMG_PDF=...)"; fi
	$(SSH) $(BRAIN) 'mkdir -p /data/ttrpg/tables /data/ttrpg/sessions'
	rsync -t -e "$(SSH)" $(OUT)/ttrpg/monsters.* $(OUT)/ttrpg/spells.* $(OUT)/ttrpg/items.* $(BRAIN):/data/ttrpg/
	rsync -rt --ignore-existing -e "$(SSH)" ttrpg/tables/ $(BRAIN):/data/ttrpg/tables/
	rsync -rt --ignore-existing -e "$(SSH)" ttrpg/sessions/ $(BRAIN):/data/ttrpg/sessions/
	rsync -rt -e "$(SSH)" $(OUT)/ttrpg/tables/ $(BRAIN):/data/ttrpg/tables/

games:
	tools/get-games.sh
	rsync -rt --ignore-existing -e "$(SSH)" games/ $(BRAIN):/data/games/

grow-data:
	$(eval BACKUP := backup/$(shell date +%Y%m%d-%H%M%S))
	mkdir -p $(BACKUP)
	$(SSH) $(BRAIN) 'fdisk -l /dev/mmcblk1' > $(BACKUP)/mmcblk1.fdisk
	rsync -a --exclude=/lost+found -e "$(SSH)" $(BRAIN):/data/ $(BACKUP)/data/
	test -d $(BACKUP)/data/notes && test -d $(BACKUP)/data/.deck
	@# Everything arrived (a case-insensitive Mac disk would merge names).
	test "$$($(SSH) $(BRAIN) 'find /data -xdev ! -path "/data/lost+found*" | wc -l')" \
		-eq "$$(find $(BACKUP)/data | wc -l)"
	@echo "Backed up partition table and all of /data to $(BACKUP)"
	COPYFILE_DISABLE=1 tar -C $(BACKUP)/data --no-xattrs --uid 0 --gid 0 -cf - . \
		| $(SSH) $(BRAIN) "$$(cat tools/grow-data.sh)"
