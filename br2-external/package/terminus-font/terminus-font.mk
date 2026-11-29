################################################################################
#
# terminus-font
#
################################################################################

TERMINUS_FONT_VERSION = 4.49.1
TERMINUS_FONT_SITE = https://downloads.sourceforge.net/project/terminus-font/terminus-font-4.49
TERMINUS_FONT_LICENSE = OFL-1.1
TERMINUS_FONT_LICENSE_FILES = OFL.TXT
TERMINUS_FONT_DEPENDENCIES = host-python3

# The sizes the launcher offers (8x16, 10x20, 12x24, 16x32), normal (n)
# and bold (b). "ter-v" is the full 512-glyph
# console set (box drawing, Latin, Greek, Cyrillic), as Spleen's.
# Plus 8x14 for Brogue (deck-roguelike): 106x34 cells fill the 854x480 screen.
TERMINUS_FONT_FILES = $(foreach s,16 20 24 32,$(foreach w,n b,ter-v$(s)$(w).psf)) ter-v14n.psf

define TERMINUS_FONT_BUILD_CMDS
	$(MAKE) -C $(@D) INT=$(HOST_DIR)/bin/python3 $(TERMINUS_FONT_FILES)
endef

define TERMINUS_FONT_INSTALL_TARGET_CMDS
	for f in $(TERMINUS_FONT_FILES); do \
		$(INSTALL) -D -m 0644 $(@D)/$$f \
			$(TARGET_DIR)/usr/share/consolefonts/$$f || exit 1; \
	done
endef

$(eval $(generic-package))
