################################################################################
#
# umoria
#
################################################################################

UMORIA_VERSION = 5.6.0
UMORIA_SITE = $(call github,dungeons-of-moria,umoria,v$(UMORIA_VERSION))
UMORIA_LICENSE = GPL-3.0+
UMORIA_LICENSE_FILES = files/COPYING
UMORIA_DEPENDENCIES = ncurses

# Help files read-only in /usr/share/moria; the score file in /data. The
# save file ("moria-save") lands in the working directory, which
# deck-roguelike sets to /data/games/moria. -fcommon: 1990s C with
# tentative definitions in several files.
define UMORIA_BUILD_CMDS
	sed -i -e 's|"/home/dgrabiner/moria-5.6/files/scores"|"/data/games/moria/scores"|' \
		-e 's|/home/dgrabiner/moria-5.6/files/|/usr/share/moria/|' \
		$(@D)/source/config.h
	cd $(@D)/source && $(TARGET_CC) $(TARGET_CFLAGS) -fcommon -w \
		-I. -o ../moria *.c ../unix/unix.c $(TARGET_LDFLAGS) -lncurses
endef

define UMORIA_INSTALL_TARGET_CMDS
	$(INSTALL) -D -m 0755 $(@D)/moria $(TARGET_DIR)/usr/bin/moria
	for f in hours news COPYING origcmds.hlp owizcmds.hlp roglcmds.hlp \
		rwizcmds.hlp version.hlp welcome.hlp; do \
		$(INSTALL) -D -m 0644 $(@D)/files/$$f \
			$(TARGET_DIR)/usr/share/moria/$$f || exit 1; \
	done
endef

$(eval $(generic-package))
