################################################################################
#
# angband
#
################################################################################

ANGBAND_VERSION = 4.2.6
ANGBAND_SOURCE = Angband-$(ANGBAND_VERSION).tar.gz
ANGBAND_SITE = https://github.com/angband/angband/releases/download/$(ANGBAND_VERSION)
ANGBAND_LICENSE = GPL-2.0 or Angband license
ANGBAND_LICENSE_FILES = docs/copying.rst
ANGBAND_DEPENDENCIES = ncurses
ANGBAND_CONF_ENV = NCURSES_CONFIG=$(STAGING_DIR)/usr/bin/ncursesw6-config
ANGBAND_CONF_OPTS = --enable-curses --disable-x11 --disable-sdl --disable-sdl2 \
	--disable-sdl-mixer --disable-sdl2-mixer --with-private-dirs

# The graphical front ends' tiles, sounds, fonts and icons (~23 MB) would
# only cost RAM: the rootfs is an initramfs.
define ANGBAND_REMOVE_GRAPHICS
	rm -rf $(TARGET_DIR)/usr/share/angband/tiles \
		$(TARGET_DIR)/usr/share/angband/sounds \
		$(TARGET_DIR)/usr/share/angband/fonts \
		$(TARGET_DIR)/usr/share/angband/icons
endef
ANGBAND_POST_INSTALL_TARGET_HOOKS += ANGBAND_REMOVE_GRAPHICS

# It installs to /usr/games, which is not on the deck's PATH.
define ANGBAND_MOVE_BINARY
	mv $(TARGET_DIR)/usr/games/angband $(TARGET_DIR)/usr/bin/angband
	rmdir $(TARGET_DIR)/usr/games 2>/dev/null || true
endef
ANGBAND_POST_INSTALL_TARGET_HOOKS += ANGBAND_MOVE_BINARY

$(eval $(autotools-package))
