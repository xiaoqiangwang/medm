#*************************************************************************
# Copyright (c) 2002 The University of Chicago, as Operator of Argonne
# National Laboratory.
# Copyright (c) 2002 The Regents of the University of California, as
# Operator of Los Alamos National Laboratory.
# This file is distributed subject to a Software License Agreement found
# in the file LICENSE that is included with this distribution.
#*************************************************************************
#
# $Id$
#
TOP = ../../..
include $(TOP)/configure/CONFIG

# Optimization
#HOST_OPT = NO

# Compiler specific
GCC_WARN_YES = -Wall

CMPLR = STRICT

# Use pkg-config for GTK flags/libs.  If gtk4-x11 is available, use its
# package (which depends on gtk4 and adds the X11 libraries); otherwise
# fall back to gtk4 alone and disable the X11-only window positioning code.
GTK4_PKGS = gtk4
ifeq ($(shell pkg-config --exists gtk4-x11 2>/dev/null && echo yes),yes)
  GTK4_PKGS = gtk4-x11
  USR_CFLAGS += -DMEDM_HAVE_GTK4_X11
  USR_CXXFLAGS += -DMEDM_HAVE_GTK4_X11
endif
GTK4_CFLAGS = $(shell pkg-config --cflags $(GTK4_PKGS) 2>/dev/null)
USR_CFLAGS += $(GTK4_CFLAGS)
USR_CXXFLAGS += $(GTK4_CFLAGS)
USR_LDFLAGS += $(shell pkg-config --libs-only-L $(GTK4_PKGS) 2>/dev/null) \
               $(shell pkg-config --libs-only-other $(GTK4_PKGS) 2>/dev/null)
GTK4_SYS_LIBS = $(patsubst -l%,%,$(shell pkg-config --libs-only-l $(GTK4_PKGS) 2>/dev/null))

# Plotting backend
USR_CFLAGS += -DSCIPLOT
USR_CXXFLAGS += -DSCIPLOT

PROD_HOST = medm

ifdef USE_LOGDAEMON
USR_INCLUDES += -I../../../SDDSepics/logDaemon
USR_CFLAGS += -DUSE_LOGDAEMON
endif

PROD_LIBS =

# pvxs on this host was built against MacPorts libevent.  The EPICS pvxs
# module normally injects -L/opt/local/lib ahead of pkg-config's GTK4 library
# directory so that event_core/event_pthreads can be linked explicitly.  That
# search path can make -lgtk-4 resolve to MacPorts' GTK instead of the GTK
# selected by pkg-config (e.g. the native GStreamer GTK4).  libpvxs records
# its libevent dependencies itself, so suppress the explicit event link
# entries and keep the GTK4 pkg-config library path authoritative.
LIBEVENT_PREFIX :=
LIBEVENT_BUNDLE_LIBS :=
LIBEVENT_SYS_LIBS :=
INCLUDES := $(filter-out -I/opt/local/include,$(INCLUDES))

# Both CA and PVA/pvxs backends are always linked into medm.  The backend
# used at runtime is selected with the medm command-line option
# -pvBackend ca|pva.  The build-time default can be changed with
# MEDM_DEFAULT_PV_BACKEND=PVA.
MEDM_DEFAULT_PV_BACKEND ?= CA
ifeq ($(MEDM_DEFAULT_PV_BACKEND),PVA)
  USR_CFLAGS += -DMEDM_DEFAULT_PV_BACKEND_PVA
  USR_CXXFLAGS += -DMEDM_DEFAULT_PV_BACKEND_PVA
endif

ca_DIR = $(EPICS_BASE_LIB)
pvxs_DIR = $(EPICS_BASE_LIB)
Com_DIR = $(EPICS_BASE_LIB)
PROD_LIBS += ca pvxs Com
SRCS += medmPV.c
SRCS += medmCA.c
SRCS += medmPVA.cpp

# Force a rebuild/relink when the default backend selection changes, without
# requiring a clean build.  The stamp lives in the architecture build dir and
# is a prerequisite of medmPV.o (which contains the compiled-in default) and
# of the executable.
ifneq ($(filter O.%,$(notdir $(CURDIR))),)
MEDM_BACKEND_STAMP = .medm_pv_backend
_prev_medm_backend := $(strip $(shell cat $(MEDM_BACKEND_STAMP) 2>/dev/null))
ifneq ($(_prev_medm_backend),$(MEDM_DEFAULT_PV_BACKEND))
_medm_backend_change := $(shell printf '%s\n' '$(MEDM_DEFAULT_PV_BACKEND)' > $(MEDM_BACKEND_STAMP))
endif
PROD_DEPLIBS += $(MEDM_BACKEND_STAMP)
medmPV$(OBJ): $(MEDM_BACKEND_STAMP)
endif

USR_SYS_LIBS_DEFAULT = $(GTK4_SYS_LIBS) m
USR_SYS_LIBS_Linux = $(GTK4_SYS_LIBS) m
USR_SYS_LIBS_Darwin = $(GTK4_SYS_LIBS)
USR_SYS_LIBS_WIN32 = $(GTK4_SYS_LIBS)

ifneq (,$(findstring mingw,$(EPICS_HOST_ARCH)))
  USR_CFLAGS_WIN32 += -DWIN32 -D_WINDOWS
  USR_LDFLAGS_WIN32 += -mwindows
else
  WIN32_RUNTIME=MD
  USR_CFLAGS_WIN32 += /DWIN32 /D_WINDOWS
  USR_LDFLAGS_WIN32 += /SUBSYSTEM:WINDOWS
endif

ifdef USE_LOGDAEMON
USR_LIBS_Linux += LogD BS
LogD_DIR = $(EPICS_EXTENSIONS_LIB)
endif

# GTK4/Cairo MEDM sources
SRCS += medm.c
SRCS += medmGtk.c
SRCS += dialogs.c
SRCS += help.c
SRCS += medmCommon.c
SRCS += display.c
SRCS += medmDisplay.c
SRCS += medmWidget.c
SRCS += utils.c
SRCS += medmMonitor.c
SRCS += medmControl.c
SRCS += medmRectangle.c
SRCS += medmOval.c
SRCS += medmArc.c
SRCS += medmText.c
SRCS += medmTextUpdate.c
SRCS += medmBar.c
SRCS += medmIndicator.c
SRCS += medmMeter.c
SRCS += medmStripChart.c
SRCS += medmSciPlot.c
SRCS += medmCartesianPlot.c
SRCS += updateMonitors.c
SRCS += medmPolyline.c
SRCS += medmPolygon.c
SRCS += medmImage.c
SRCS += executeControllers.c
SRCS += medmValuator.c
SRCS += medmTextEntry.c
SRCS += medmMessageButton.c
SRCS += medmChoiceButtons.c
SRCS += medmMenu.c
SRCS += medmRelatedDisplay.c
SRCS += medmShellCommand.c
SRCS += medmByte.c
SRCS += medmWheelSwitch.c
SRCS += medmComposite.c
SRCS += medmEditGtk.c
SRCS += medmUndo.c
SRCS += objectPalette.c
SRCS += medmPixmap.c
SRCS += resourcePalette.c

RCS_WIN32 += medm.rc

include $(TOP)/configure/RULES

# medm.rc references the icon relative to the architecture build directory
# (../medm.ico), where windres/rc runs for both MinGW and MSVC.  Keep the
# make dependency for Resource suffixes (.res / .coff).
ifneq (,$(RES))
medm$(RES):../medm.ico
endif

# **************************** Emacs Editing Sequences *****************
# Local Variables:
# mode: makefile
# End:
