# -*- Mode: makefile-gmake; tab-width: 4; indent-tabs-mode: t -*-
#
# This file is part of the LibreOffice project.
#
# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at http://mozilla.org/MPL/2.0/.
#

$(eval $(call gb_CppunitTest_CppunitTest,officelabs_job))

$(eval $(call gb_CppunitTest_set_include,officelabs_job,\
	$$(INCLUDE) \
	-I$(SRCDIR)/officelabs/inc \
))

$(eval $(call gb_CppunitTest_add_exception_objects,officelabs_job, \
	officelabs/qa/cppunit/test_main_thread \
	officelabs/qa/cppunit/test_officelabs_job \
))

$(eval $(call gb_CppunitTest_use_libraries,officelabs_job, \
	officelabs \
	comphelper \
	cppu \
	cppuhelper \
	test \
	unotest \
	vcl \
	sal \
	subsequenttest \
	sfx \
	utl \
	tl \
))

$(eval $(call gb_CppunitTest_use_externals,officelabs_job,\
	boost_headers \
	libxml2 \
))

$(eval $(call gb_CppunitTest_use_sdk_api,officelabs_job))

# The start-center registration operation exists only in a CEF build (project#418).
ifeq ($(ENABLE_CEF),TRUE)
$(eval $(call gb_CppunitTest_add_defs,officelabs_job,-DHAVE_FEATURE_CEF))
endif

$(eval $(call gb_CppunitTest_use_ure,officelabs_job))
$(eval $(call gb_CppunitTest_use_vcl,officelabs_job))

$(eval $(call gb_CppunitTest_use_rdb,officelabs_job,services))

$(eval $(call gb_CppunitTest_use_configuration,officelabs_job))

# vim: set noet sw=4 ts=4:
