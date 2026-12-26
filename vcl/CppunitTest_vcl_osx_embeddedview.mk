# -*- Mode: makefile-gmake; tab-width: 4; indent-tabs-mode: t -*-
#
# This file is part of the LibreOffice project.
#
# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at http://mozilla.org/MPL/2.0/.
#

$(eval $(call gb_CppunitTest_CppunitTest,vcl_osx_embeddedview))

$(eval $(call gb_CppunitTest_set_include,vcl_osx_embeddedview,\
    $$(INCLUDE) \
    -I$(SRCDIR)/vcl/inc \
))

$(eval $(call gb_CppunitTest_add_objcxxobjects,vcl_osx_embeddedview, \
	vcl/qa/cppunit/osx_embeddedview \
))

$(eval $(call gb_CppunitTest_use_libraries,vcl_osx_embeddedview, \
	sal \
))

$(eval $(call gb_CppunitTest_use_system_darwin_frameworks,vcl_osx_embeddedview,\
	Cocoa \
))

# vim: set noet sw=4 ts=4:
