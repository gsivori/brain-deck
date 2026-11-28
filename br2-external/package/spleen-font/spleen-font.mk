################################################################################
#
# spleen-font
#
################################################################################

SPLEEN_FONT_VERSION = 2.1.0
SPLEEN_FONT_SOURCE = spleen-$(SPLEEN_FONT_VERSION).tar.gz
SPLEEN_FONT_SITE = https://github.com/fcambus/spleen/releases/download/$(SPLEEN_FONT_VERSION)
SPLEEN_FONT_LICENSE = BSD-2-Clause
SPLEEN_FONT_LICENSE_FILES = LICENSE

# The sizes the launcher offers (no 10x20 in Spleen), and 6x12 for
# Brogue, which needs a 100x34 console (deck-roguelike).
SPLEEN_FONT_SIZES = 6x12 8x16 12x24 16x32

define SPLEEN_FONT_INSTALL_TARGET_CMDS
	for s in $(SPLEEN_FONT_SIZES); do \
		$(INSTALL) -D -m 0644 $(@D)/spleen-$$s.psfu \
			$(TARGET_DIR)/usr/share/consolefonts/spleen-$$s.psfu || exit 1; \
	done
endef

$(eval $(generic-package))
