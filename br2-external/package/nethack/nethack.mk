################################################################################
#
# nethack
#
################################################################################

NETHACK_VERSION = 5.0.0
NETHACK_SITE = $(call github,NetHack,NetHack,NetHack-$(NETHACK_VERSION)_Released)
NETHACK_LICENSE = NGPL
NETHACK_LICENSE_FILES = dat/license
NETHACK_DEPENDENCIES = ncurses
NETHACK_LUA_VERSION = 5.4.8
NETHACK_EXTRA_DOWNLOADS = https://www.nethack.org/download/thirdparty/lua-$(NETHACK_LUA_VERSION).tar.gz
NETHACK_DATA = $(@D)/host/dat

# NetHack 5.0 keeps levels, dungeon and quests as Lua text, so its data files
# are portable: makedefs runs on the host in a separate copy of the tree (its
# objects land in src/), and the game is built for the target in $(@D).
# No dlb: the data stay plain files.
define NETHACK_BUILD_CMDS
	mkdir -p $(@D)/lib
	tar -xzf $(NETHACK_DL_DIR)/lua-$(NETHACK_LUA_VERSION).tar.gz -C $(@D)/lib
	cp $(NETHACK_PKGDIR)/brain.hints $(@D)/sys/unix/hints/brain
	cd $(@D) && sh sys/unix/setup.sh sys/unix/hints/brain
	rm -rf $(@D)/host && mkdir $(@D)/host
	tar -C $(@D) --exclude=./host -cf - . | tar -C $(@D)/host -xf -
	$(MAKE1) -C $(@D)/host/util makedefs CC="$(HOSTCC)"
	$(MAKE1) -C $(@D)/host/dat data rumors oracles engrave epitaph bogusmon options
	$(TARGET_MAKE_ENV) $(MAKE) -C $(@D)/lib/lua-$(NETHACK_LUA_VERSION)/src a \
		CC="$(TARGET_CC)" AR="$(TARGET_AR) rcu" RANLIB="$(TARGET_RANLIB)" \
		SYSCFLAGS=-DLUA_USE_POSIX MYCFLAGS="$(TARGET_CFLAGS)"
	mkdir -p $(@D)/lib/lua
	cp $(@D)/lib/lua-$(NETHACK_LUA_VERSION)/src/liblua.a \
		$(@D)/lib/lua/liblua-$(NETHACK_LUA_VERSION).a
	$(MAKE1) -C $(@D) include/nhlua.h LUA_VERSION=$(NETHACK_LUA_VERSION)
	$(TARGET_MAKE_ENV) $(MAKE1) -C $(@D)/src nethack \
		CC="$(TARGET_CC)" AR="$(TARGET_AR)" LUA_VERSION=$(NETHACK_LUA_VERSION)
endef

define NETHACK_INSTALL_TARGET_CMDS
	$(INSTALL) -D -m 0755 $(@D)/src/nethack $(TARGET_DIR)/usr/bin/nethack
	mkdir -p $(TARGET_DIR)/usr/share/nethack
	cd $(NETHACK_DATA) && $(INSTALL) -m 0644 \
		help hh cmdhelp keyhelp history opthelp optmenu usagehlp wizhelp \
		tribute license symbols *.lua \
		bogusmon data engrave epitaph oracles options rumors \
		$(TARGET_DIR)/usr/share/nethack/
	# No gdb on the Brain: sysconf names a missing GDBPATH, an error at start.
	sed -e 's/^GDBPATH=/#GDBPATH=/' -e 's/^PANICTRACE_GDB=.*/PANICTRACE_GDB=0/' \
		$(@D)/sys/unix/sysconf > $(TARGET_DIR)/usr/share/nethack/sysconf
endef

$(eval $(generic-package))
