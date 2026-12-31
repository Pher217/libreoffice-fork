# -*- Mode: makefile-gmake; tab-width: 4; indent-tabs-mode: t -*-
#
# This file is part of the LibreOffice project.
#
# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at http://mozilla.org/MPL/2.0/.
#

$(eval $(call gb_CppunitTest_CppunitTest,cui_version_test))

$(eval $(call gb_CppunitTest_add_exception_objects,cui_version_test, \
	cui/qa/unit/cui-version-test \
))

$(eval $(call gb_CppunitTest_set_include,cui_version_test,\
	-I$(SRCDIR)/cui/source/inc \
	$$(INCLUDE) \
))

$(eval $(call gb_CppunitTest_use_libraries,cui_version_test, \
	sal \
))

$(eval $(call gb_CppunitTest_use_external,cui_version_test,boost_headers))

# vim: set noet sw=4 ts=4:
