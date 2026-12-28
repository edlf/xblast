# SPDX-License-Identifier: GPL-2.0-only

#
# This file contains rules which are shared between multiple Makefiles.
#

#
# False targets.
#
.PHONY: dummy

#
# Special variables which should not be exported
#
unexport subdirs

comma	:= ,

OBJECTS := $(addprefix $(TOPDIR)/output/obj/,$(sort $(O_TARGET)))

#
# Get things started.
#
first_rule: sub_dirs $(OBJECTS)

.DELETE_ON_ERROR:

SUB_DIRS	:= $(subdir)

#
# Common rules. The compiler writes the headers that each file uses to a .d file.
# -MP: a deleted header isn't an error. output/obj/flags changes when the options do.
#
DEPEND := -MMD -MP

$(TOPDIR)/output/obj/%.o: %.c Makefile $(TOPDIR)/Rules.make $(TOPDIR)/output/obj/flags
	$(CC) $(INCLUDE_ALL) $(CFLAGS) $(EXTRA_CFLAGS) $(DEPEND) -o $@ -c $<

$(TOPDIR)/output/obj/%.o: %.S Makefile $(TOPDIR)/Rules.make $(TOPDIR)/output/obj/flags
	$(CC) $(INCLUDE_ALL) -DASSEMBLER $(CFLAGS) $(DEPEND) -o $@ -c $<

-include $(wildcard $(OBJECTS:.o=.d))

#
# A rule to make subdirectories
#
subdir-list = $(sort $(patsubst %,_subdir_%,$(SUB_DIRS)))
sub_dirs: dummy $(subdir-list)

ifdef SUB_DIRS
$(subdir-list) : dummy
	$(MAKE) -C $(patsubst _subdir_%,%,$@)
endif

#
# A rule to do nothing
#
dummy:

