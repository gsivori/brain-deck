################################################################################
#
# brogue-ce
#
################################################################################

BROGUE_CE_VERSION = 1.15.1
BROGUE_CE_SITE = $(call github,tmewett,BrogueCE,v$(BROGUE_CE_VERSION))
BROGUE_CE_LICENSE = AGPL-3.0+
BROGUE_CE_LICENSE_FILES = LICENSE.txt
BROGUE_CE_DEPENDENCIES = ncurses

# Terminal only, no SDL. Saves and recordings go to the working directory
# (deck-roguelike runs it in /data/games/brogue).
define BROGUE_CE_BUILD_CMDS
	$(TARGET_MAKE_ENV) $(MAKE) -C $(@D) CC="$(TARGET_CC)" \
		TERMINAL=YES GRAPHICS=NO RELEASE=YES DATADIR=/usr/share/brogue \
		bin/brogue
endef

define BROGUE_CE_INSTALL_TARGET_CMDS
	$(INSTALL) -D -m 0755 $(@D)/bin/brogue $(TARGET_DIR)/usr/bin/brogue
endef

$(eval $(generic-package))
