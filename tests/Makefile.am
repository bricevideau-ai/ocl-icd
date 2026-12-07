
# The `:;' works around a Bash 3.2 bug when the output is not writable.
$(srcdir)/package.m4: $(top_srcdir)/configure.ac
	:;{ \
	  echo '# Signature of the current package.' && \
	  echo 'm4_define([AT_PACKAGE_NAME],' && \
	  echo '  [$(PACKAGE_NAME)])' && \
	  echo 'm4_define([AT_PACKAGE_TARNAME],' && \
	  echo '  [$(PACKAGE_TARNAME)])' && \
	  echo 'm4_define([AT_PACKAGE_VERSION],' && \
	  echo '  [$(PACKAGE_VERSION)])' && \
	  echo 'm4_define([AT_PACKAGE_STRING],' && \
	  echo '  [$(PACKAGE_STRING)])' && \
	  echo 'm4_define([AT_PACKAGE_BUGREPORT],' && \
	  echo '  [$(PACKAGE_BUGREPORT)])'; \
	  echo 'm4_define([AT_PACKAGE_URL],' && \
	  echo '  [$(PACKAGE_URL)])'; \
	  echo 'm4_define([AT_PACKAGE_OPENCL_VERSION],' && \
	  echo '  [$(OPENCL_VERSION)])'; \
	} >'$(srcdir)/package.m4'

TESTSUITES_SRC = testsuite.at testsuite-standard.at testsuite-workaround.at testsuite-default-platform.at testsuite-trailing-args.at
EXTRA_DIST = $(TESTSUITES_SRC) $(srcdir)/package.m4 $(TESTSUITE) atlocal.in atenv.m4
TESTSUITE = $(srcdir)/testsuite
DISTCLEANFILES = atconfig

# The compile-fail control (rust/tests/) is the negative control for the
# typed-forwarder design: a too-short call against a wide slot signature must
# be REJECTED by rustc with E0061. Rust-loader builds only -- the C loader has
# no such invariant, and rustc need not exist in a C-only build environment.
if RUST_LOADER
RUST_COMPILE_FAIL = compile-fail-control
else
RUST_COMPILE_FAIL =
endif

check-local: atconfig atlocal $(TESTSUITE) $(RUST_COMPILE_FAIL)
	$(SHELL) '$(TESTSUITE)' $(TESTSUITEFLAGS)

compile-fail-control: $(top_srcdir)/rust/tests/check_compile_fail.sh \
                      $(top_srcdir)/rust/tests/compile_fail_arity.rs
	cp $(top_srcdir)/rust/tests/check_compile_fail.sh ./compile-fail-control.sh
	cp $(top_srcdir)/rust/tests/compile_fail_arity.rs ./compile_fail_arity.rs
	chmod +x ./compile-fail-control.sh
	sh ./compile-fail-control.sh

CLEANFILES = compile-fail-control.sh compile_fail_arity.rs

installcheck-local: atconfig atlocal $(TESTSUITE)
	$(SHELL) '$(TESTSUITE)' AUTOTEST_PATH='$(bindir):$(abs_top_builddir)' \
	$(TESTSUITEFLAGS)

clean-local:
	test ! -f '$(TESTSUITE)' || \
	$(SHELL) '$(TESTSUITE)' --clean

AUTOM4TE = $(SHELL) $(top_srcdir)/build-aux/missing --run autom4te
AUTOTEST = $(AUTOM4TE) --language=autotest
$(TESTSUITE): $(TESTSUITES_SRC) $(srcdir)/package.m4 $(srcdir)/atenv.m4
	$(AUTOTEST) -I '$(srcdir)' -o $@.tmp $@.at
	mv $@.tmp $@


