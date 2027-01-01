.MAIN: emc

.for target in emc install uninstall apicheck check test clean dist
${target}:
	@command -v gmake >/dev/null 2>&1 || { echo "GNU make is required; install the gmake package"; exit 1; }
	@gmake ${target}
.endfor
