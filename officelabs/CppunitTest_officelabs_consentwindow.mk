# -*- Mode: makefile-gmake; tab-width: 4; indent-tabs-mode: t -*-
#
# This file is part of the LibreOffice project.
#
# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at http://mozilla.org/MPL/2.0/.
#

# The test includes ConsentBridge.cxx and gives it a fake agent, so it does not
# link the officelabs library. VCL_INTERNALS is for the toolkit headers.
$(eval $(call gb_CppunitTest_CppunitTest,officelabs_consentwindow))

$(eval $(call gb_CppunitTest_set_include,officelabs_consentwindow,\
	$$(INCLUDE) \
	-I$(SRCDIR)/officelabs/inc \
))

$(eval $(call gb_CppunitTest_add_defs,officelabs_consentwindow,\
	-DOFFICELABS_DLLIMPLEMENTATION \
	-DVCL_INTERNALS \
))

$(eval $(call gb_CppunitTest_add_exception_objects,officelabs_consentwindow, \
	officelabs/qa/cppunit/test_consent_window \
))

$(eval $(call gb_CppunitTest_use_libraries,officelabs_consentwindow, \
	comphelper \
	cppu \
	sal \
	test \
	tl \
	unotest \
	vcl \
))

$(eval $(call gb_CppunitTest_use_externals,officelabs_consentwindow,\
	boost_headers \
	icu_headers \
	icuuc \
))

$(eval $(call gb_CppunitTest_use_sdk_api,officelabs_consentwindow))

$(eval $(call gb_CppunitTest_use_ure,officelabs_consentwindow))
$(eval $(call gb_CppunitTest_use_vcl,officelabs_consentwindow))

$(eval $(call gb_CppunitTest_use_rdb,officelabs_consentwindow,services))

$(eval $(call gb_CppunitTest_use_configuration,officelabs_consentwindow))

# vim: set noet sw=4 ts=4:
