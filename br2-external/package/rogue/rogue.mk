################################################################################
#
# rogue
#
################################################################################

ROGUE_VERSION = 5.4.4
ROGUE_SITE = $(call github,Davidslv,rogue,$(ROGUE_VERSION))
ROGUE_LICENSE = BSD-3-Clause
ROGUE_LICENSE_FILES = LICENSE.TXT
ROGUE_DEPENDENCIES = ncurses
# Saves go to $HOME/rogue.save; deck-roguelike sets HOME to /data/games/rogue.
ROGUE_CONF_OPTS = \
	--enable-scorefile=/data/games/rogue/rogue.scr \
	--enable-lockfile=/data/games/rogue/rogue.lck

define ROGUE_INSTALL_TARGET_CMDS
	$(INSTALL) -D -m 0755 $(@D)/rogue $(TARGET_DIR)/usr/bin/rogue
endef

$(eval $(autotools-package))
