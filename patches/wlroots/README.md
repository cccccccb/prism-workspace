# Transparent scene draw suppression

The patch targets upstream wlroots 0.18.2 (MIT), archive SHA256 checked by
`tools/build-wlroots.sh`. It skips texture import/submission only for exact zero
opacity with premultiplied blending, preserving output sample emission, visibility,
frame delivery and debug overlays. It does not disable scene nodes, change ABI,
or intercept GL calls. Replacement blending remains untouched.

Build into an isolated prefix with `tools/build-wlroots.sh ARCHIVE WORK PREFIX`;
append a Meson cross file for a cross build. The script accepts the original Debian
upstream archive, not an arbitrary distro binary. Keep the complete Meson feature
summary and dependency provenance. Configure Prism with `-DPRISM_WLROOTS_RUNTIME_LIBRARY=PREFIX/lib/libwlroots-0.18.so`.
CMake copies it into the build and installs it in `lib/prism/wm`; only prism-wm
receives a relative runtime search path. The complete build manifest includes this copy;
using an unpatched system wlroots remains functional but does not gain this saving.
Do not replace system wlroots in a test. Compare against an unpatched build of the
same upstream source/configuration to separate distro/build differences from the patch.

Regression coverage must include alpha transitions, output enter/leave, frame and
presentation feedback, source destruction and native restoration. Check normal and
debug rendering; retain the non-premultiplied guard even though scene opacity zero
currently implies an empty opaque region. This patch has not been submitted upstream.
