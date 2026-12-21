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
endif
USR_CFLAGS += $(shell pkg-config --cflags $(GTK4_PKGS) 2>/dev/null)
USR_LDFLAGS += $(shell pkg-config --libs-only-L $(GTK4_PKGS) 2>/dev/null) \
               $(shell pkg-config --libs-only-other $(GTK4_PKGS) 2>/dev/null)
GTK4_SYS_LIBS = $(patsubst -l%,%,$(shell pkg-config --libs-only-l $(GTK4_PKGS) 2>/dev/null))

# Plotting backend
USR_CFLAGS += -DSCIPLOT

PROD_HOST = medm

ifdef USE_LOGDAEMON
USR_INCLUDES += -I../../../SDDSepics/logDaemon
USR_CFLAGS += -DUSE_LOGDAEMON
endif

PROD_LIBS =

# EPICS Channel Access
ca_DIR = $(EPICS_BASE_LIB)
Com_DIR = $(EPICS_BASE_LIB)
PROD_LIBS += ca Com
SRCS += medmCA.c

USR_SYS_LIBS_DEFAULT = $(GTK4_SYS_LIBS) m
USR_SYS_LIBS_Linux = $(GTK4_SYS_LIBS) m
USR_SYS_LIBS_Darwin = $(GTK4_SYS_LIBS)

WIN32_RUNTIME=MD
USR_CFLAGS_WIN32 += /DWIN32 /D_WINDOWS
USR_LDFLAGS_WIN32 += /SUBSYSTEM:WINDOWS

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

medm.res:../medm.ico

# **************************** Emacs Editing Sequences *****************
# Local Variables:
# mode: makefile
# End:
