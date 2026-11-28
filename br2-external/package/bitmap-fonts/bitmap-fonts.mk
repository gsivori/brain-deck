################################################################################
#
# bitmap-fonts
#
################################################################################

# Hand-drawn bitmap fonts, converted on the build host by font2psf.c (next
# to this file) into console fonts in the launcher's four sizes (8x16,
# 10x20, 12x24, 16x32, or the font's nearest: launcher/deck.c). A size the
# font lacks is one of its smaller ones with the pixels doubled.
BITMAP_FONTS_VERSION = 1.11.6
BITMAP_FONTS_SITE = $(call github,sunaku,tamzen-font,Tamzen-$(BITMAP_FONTS_VERSION))
BITMAP_FONTS_TTYP0 = uw-ttyp0-2.1.tar.gz
BITMAP_FONTS_LEGGIE = 3.2.tar.gz
BITMAP_FONTS_OLDSCHOOL = oldschool_pc_font_pack_v2.2_linux.zip
BITMAP_FONTS_EXTRA_DOWNLOADS = \
	https://people.mpi-inf.mpg.de/~uwe/misc/uw-ttyp0/$(BITMAP_FONTS_TTYP0) \
	https://github.com/wikkyk/leggie/archive/refs/tags/$(BITMAP_FONTS_LEGGIE) \
	https://int10h.org/oldschool-pc-fonts/download/$(BITMAP_FONTS_OLDSCHOOL)
BITMAP_FONTS_LICENSE = Tamsyn licence (Tamzen), ttyp0 licence (UW ttyp0), CC-BY-4.0 (Leggie), CC-BY-SA-4.0 (Oldschool PC Font Pack)
BITMAP_FONTS_LICENSE_FILES = tamzen/LICENSE ttyp0/LICENSE leggie/LICENCE oldschool/LICENSE.TXT
BITMAP_FONTS_DEPENDENCIES = host-freetype host-python3

# output name : source font : scale
BITMAP_FONTS_FILES = \
	tamzen-8x16:tamzen/bdf/Tamzen8x16r.bdf:1 \
	tamzen-10x20:tamzen/bdf/Tamzen10x20r.bdf:1 \
	tamzen-12x24:tamzen/bdf/Tamzen6x12r.bdf:2 \
	tamzen-16x32:tamzen/bdf/Tamzen8x16r.bdf:2 \
	tamzenb-8x16:tamzen/bdf/Tamzen8x16b.bdf:1 \
	tamzenb-10x20:tamzen/bdf/Tamzen10x20b.bdf:1 \
	tamzenb-12x24:tamzen/bdf/Tamzen6x12b.bdf:2 \
	tamzenb-16x32:tamzen/bdf/Tamzen8x16b.bdf:2 \
	ttyp0-8x16:ttyp0/t0-16-uni.bdf:1 \
	ttyp0-9x18:ttyp0/t0-18-uni.bdf:1 \
	ttyp0-11x22:ttyp0/t0-22-uni.bdf:1 \
	ttyp0-14x30:ttyp0/t0-30-uni.bdf:1 \
	ttyp0b-8x16:ttyp0/t0-16b-uni.bdf:1 \
	ttyp0b-9x18:ttyp0/t0-18b-uni.bdf:1 \
	ttyp0b-11x22:ttyp0/t0-22b-uni.bdf:1 \
	ttyp0b-14x30:ttyp0/t0-30b-uni.bdf:1 \
	leggie-9x16:leggie/leggie-16v.bdf:1 \
	leggie-9x18:leggie/leggie-18.bdf:1 \
	leggie-12x24:leggie/leggie-24.bdf:1 \
	leggie-18x32:leggie/leggie-16v.bdf:2 \
	ibm-9x16:oldschool/otb/BmPlus_IBM_VGA_9x16.otb:1 \
	ibm-12x20:oldschool/otb/BmPlus_IBM_XGA-AI_12x20.otb:1 \
	ibm-12x24:oldschool/otb/Bm437_IBM_XGA-AI_12x23.otb:1 \
	ibm-16x32:oldschool/otb/BmPlus_IBM_VGA_8x16.otb:2

define BITMAP_FONTS_EXTRACT_CMDS
	mkdir -p $(@D)/tamzen $(@D)/ttyp0 $(@D)/leggie $(@D)/oldschool
	$(call suitable-extractor,$(BITMAP_FONTS_SOURCE)) $(BITMAP_FONTS_DL_DIR)/$(BITMAP_FONTS_SOURCE) | \
		$(TAR) --strip-components=1 -C $(@D)/tamzen $(TAR_OPTIONS) -
	$(ZCAT) $(BITMAP_FONTS_DL_DIR)/$(BITMAP_FONTS_TTYP0) | \
		$(TAR) --strip-components=1 -C $(@D)/ttyp0 $(TAR_OPTIONS) -
	$(ZCAT) $(BITMAP_FONTS_DL_DIR)/$(BITMAP_FONTS_LEGGIE) | \
		$(TAR) --strip-components=1 -C $(@D)/leggie $(TAR_OPTIONS) -
	cd $(@D)/oldschool && \
		$(HOST_DIR)/bin/python3 -m zipfile -e $(BITMAP_FONTS_DL_DIR)/$(BITMAP_FONTS_OLDSCHOOL) . && \
		mv "otb - Bm (linux bitmap)" otb
endef

# UW ttyp0's sources use its own encoding: its bdfmangle (perl, which
# Buildroot requires on the host) maps them to Unicode with the default
# stylistic variants.
define BITMAP_FONTS_BUILD_CMDS
	$(HOSTCC) $(HOST_CFLAGS) -I$(HOST_DIR)/include/freetype2 \
		-o $(@D)/font2psf $(BITMAP_FONTS_PKGDIR)/font2psf.c \
		$(HOST_LDFLAGS) -lfreetype
	cd $(@D)/ttyp0 && for s in 16 18 22 30 16b 18b 22b 30b; do \
		perl bin/bdfmangle bdf/t0-$$s.bdf VARIANTS.dat mgl/unicode.mgl \
			> t0-$$s-uni.bdf || exit 1; \
	done
	for f in $(BITMAP_FONTS_FILES); do \
		set -- $$(echo $$f | tr : ' '); \
		$(@D)/font2psf $(@D)/$$2 $$3 $(@D)/$$1.psf || exit 1; \
	done
endef

define BITMAP_FONTS_INSTALL_TARGET_CMDS
	for f in $(BITMAP_FONTS_FILES); do \
		$(INSTALL) -D -m 0644 $(@D)/$${f%%:*}.psf \
			$(TARGET_DIR)/usr/share/consolefonts/$${f%%:*}.psf || exit 1; \
	done
endef

$(eval $(generic-package))
