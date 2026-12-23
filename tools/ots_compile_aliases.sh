#!/bin/bash
# Source this to get color code variables to use during output

# Spack 1.1 (the artdaq/Spack1.1 spack-mpd) has no 'spack mpd build -G <generator>': the generator is chosen once when the
# project is created (generator=ninja). Older Spack (0.28 area) still needs '-G Ninja'. The version is the first word of
# 'spack --version', e.g. "1.1.0 (<commit>)" versus "1.0.0.dev0 (<commit>)".
ots_spack_is_1_1() {
	if ots_incremental_method_is_lean; then
		# every 'spack' command takes seconds to start, so look the version up once per terminal
		[ -n "$otsSpackVersionText" ] || otsSpackVersionText="$(spack --version 2>/dev/null)"
		[[ "$otsSpackVersionText" == 1.1.* ]]
	else
		[[ "$(spack --version 2>/dev/null)" == 1.1.* ]]
	fi
}
# OTS_INCREMENTAL_METHOD chooses how mb / ml do their work, to compare time and behavior (temporary switch):
#	spack-mpd       (default) 'spack mpd install --incremental', all the usual spack commands around it
#	spack-mpd-lean  the same install, but the spack version is looked up once per terminal and the project is selected
#	                once per build (fewer spack start-ups)
#	direct-cmake    the install step runs 'cmake --install' for each package directly, with no spack command
ots_incremental_method() {
	echo "${OTS_INCREMENTAL_METHOD:-spack-mpd}"
}
ots_incremental_method_is_lean() {
	[ "$(ots_incremental_method)" == "spack-mpd-lean" ] || [ "$(ots_incremental_method)" == "direct-cmake" ]
}
ots_mpd_generator_option() {
	if ots_spack_is_1_1; then echo ""; else echo "-G Ninja"; fi
}
# Spack 1.1 remembers the selected spack-mpd project per terminal session (a terminal set up before selecting, or a new
#	tmux pane, has none and 'spack mpd build' stops with "Project 'None' not supported"), so select this area's project
#	before each build
ots_mpd_select_project() {
	if ots_spack_is_1_1; then
		( cd "$Base" && spack mpd select . > /dev/null )
	fi
}
# the build failed if ninja stopped, or if spack mpd build itself stopped with an error (then nothing was compiled,
#	and the install step must not be run in its place)
ots_mpd_build_failed() {
	echo "$build_output" | grep -q -e "ninja: build stopped: subcommand failed." -e "==> Error"
}

# the build compiled nothing if ninja found everything up to date; then the install step (about two minutes, the same
#	work every time) is skipped, unless the last 'spack mpd install' did not finish (its marker file is still there)
ots_mpd_install_pending_marker() {
	echo "$Base/build/.ots_mpd_install_pending"
}
ots_mpd_build_did_nothing() {
	echo "$build_output" | grep -q "ninja: no work to do." && [ ! -e "$(ots_mpd_install_pending_marker)" ]
}

# setup compile aliases (for more spack debug info, use spack -d install -j$CETPKG_J 2>&1)
#============================
lockfile="/tmp/ots_compile_${OTS_SOURCE//\//_}.lock"

get_lock() {
	# Attempt to create the lock file atomically using ln
	if ! ln -s "$$" "$lockfile" 2>/dev/null; then
	# Check if the existing lock file contains a valid PID
	if [ -L "$lockfile" ]; then
			pid=$(readlink "$lockfile")
			if [ -n "$pid" ] && kill -0 "$pid" 2>/dev/null; then
		echo "Script is already running with PID $pid."
		return 1
			fi
	fi
	# If stale, remove it and try again
	rm -f "$lockfile"
	if ! ln -s "$$" "$lockfile" 2>/dev/null; then
			echo "Failed to acquire lock."
			return 1
	fi
	fi
	# Ensure lock file is removed on exit
	return 0
}

rel_lock() {
	[ -n "$lockfile" ] || return 0
	rm -f -- "$lockfile"
}

Base=$SCRIPT_DIR
escaped_srcs=$(printf '%s\n' "$OTS_SOURCE/" | sed 's/[\/&]/\\&/g')

# 'spack mpd install --incremental' only exists in newer spack-mpd; look once per terminal
ots_mpd_install_has_incremental() {
	if [ -z "$otsMpdInstallHasIncremental" ]; then
		if spack mpd install --help 2>/dev/null | grep -q -e "--incremental"; then
			otsMpdInstallHasIncremental=1
		else
			otsMpdInstallHasIncremental=0
		fi
	fi
	[ "$otsMpdInstallHasIncremental" == 1 ]
}
# line-buffered (grep --line-buffered, sed -u): each step writes into a pipe, so it would otherwise hold its output
#	until it has 4 kB, and the install messages would only show up in chunks
ots_mpd_install_output_filter() {
	sed -u s/$escaped_srcs//g | \
		   grep --line-buffered -v "Up-to-date:" | \
		   grep --line-buffered -v "\/\.\/README\.md" | \
		   grep --line-buffered -v "\/\.\/LICENSE" | \
		   grep --line-buffered -v "Set\ non-toolchain\ portion\ of" | \
		   grep --line-buffered -v "cmake --install " | \
		   grep --line-buffered -v "^[[:space:]]*$" | \
		   grep --line-buffered -v "^source .*/trace_functions\.sh$" | \
		   sed -u s/__spack_path_placeholder__//g | \
		   sed -u s/\\\[padded-to-255-chars\\\]//g | \
		   sed -u s/\ to\ \".*\"//g | \
		   sed -u s/\\\/tdaq-v......../\\\/tdaq-v_\ \ \ /g;
}
# Drop the compiler notes for '#pragma message: This header is deprecated' (e.g. the old TRACE trace.h and tracemf.h
#	headers), together with their "In file included from" chain and the source and ^~~~ lines under them.
#	The include chain lines are held until the next line shows whether they belong to such a note; any other message
#	(errors, warnings) is printed unchanged with its include chain.
ots_mpd_drop_deprecated_header_notes() {
	awk '
		/^In file included from / || (heldIncludeLines != "" && /^ +from /) { heldIncludeLines = heldIncludeLines $0 "\n"; next }
		/#pragma message: This header is deprecated/ { heldIncludeLines = ""; skippingNoteSource = 1; next }
		skippingNoteSource && /^ *[0-9]* *[|]/ { next }
		{
			skippingNoteSource = 0
			if (heldIncludeLines != "") { printf "%s", heldIncludeLines; heldIncludeLines = "" }
			print
			fflush()
		}
		END { if (heldIncludeLines != "") printf "%s", heldIncludeLines }
	'
}
# Output of 'spack mpd build' for mb, ml, mz: shorter paths, compiler errors marked, and the
#	"source .../trace_functions.sh" lines (printed by the trace spack recipe), the 'cmake --build' command line and blank
#	lines dropped (before the error markers, which add blank lines of their own); each line is shown once, as it
#	arrives, and also saved to the file given as first parameter for the checks after the build
ots_mpd_build_output_filter() {
	grep --line-buffered -v "^source .*/trace_functions\.sh$" | \
		   grep --line-buffered -v "cmake --build " | \
		   grep --line-buffered -v "^[[:space:]]*$" | \
		   ots_mpd_drop_deprecated_header_notes | \
		   sed -u s/$escaped_srcs//g | \
		   sed -u s/__spack_path_placeholder__//g | \
		   sed -u s/\\\[padded-to-255-chars\\\]//g | \
		   sed -u s/required\ from\ here/\\n\\nrequired\ from\ here\ \<=============\\n\\n/g | \
		   sed -u s/note\:\ in\ expansion\ of\ /note\:\ in\ expansion\ of\ \<=============\\n/g | \
		   sed -u s/undefined\ reference/\\n\\nundefined\ reference\ \<=============\ /g | \
		   sed -u s/\\\/tdaq-v......../\\\/tdaq-v_\ \ \ /g | \
		   tee "$1"
}
# Comparison method 'direct-cmake': run the install step of each package into its own Spack install prefix with the
#	cmake the build was configured with, and no spack command. It does not fall back to a full install and does not
#	make view links for brand-new files, as 'spack mpd install --incremental' does.
ots_mpd_install_direct() {
	local configuredCmake="$(grep "^CMAKE_COMMAND:" "$Base/build/CMakeCache.txt" 2>/dev/null | cut -d= -f2-)"
	[ -x "$configuredCmake" ] || configuredCmake="cmake"
	local presetLine packageName installPrefix
	while IFS= read -r presetLine; do
		packageName="$(echo "$presetLine" | sed 's/^ *"\(.*\)_INSTALL_PREFIX": *".*$/\1/')"
		installPrefix="$(echo "$presetLine" | sed 's/^.*_INSTALL_PREFIX": *"\(.*\)",\{0,1\} *$/\1/')"
		if [ ! -f "$Base/build/$packageName/cmake_install.cmake" ] || [ ! -d "$installPrefix" ]; then
			echo "Package $packageName has no build or no install folder ($installPrefix); run 'mi' for a full install."
			return 1
		fi
		echo "Installing $packageName"
		"$configuredCmake" --install "$Base/build/$packageName" --prefix "$installPrefix" || return $?
	done < <(grep '_INSTALL_PREFIX": *"' "$OTS_SOURCE/CMakePresets.json")
	return 0
}

# Install the built packages with 'spack mpd install': each package in srcs/ goes into its own Spack install prefix
#	(<package>_INSTALL_PREFIX in srcs/CMakePresets.json) and is registered with Spack, so the environment view links to
#	it. The install target of the top-level build directory is not used: it installs all packages into one prefix (that
#	of the last package in srcs/CMakeLists.txt), which leaves stray copies of other packages' libraries there, and the
#	view can then link a library to such an old stray copy instead of its own package prefix.
#
# First parameter "incremental" (mb, ml): 'spack mpd install --incremental' only copies the built files into the package
#	prefixes and skips registering the packages with Spack, which is needed only after a clean build or new package
#	hashes (spack-mpd does the full install by itself if a package prefix is not prepared yet). Without it: full install.
# Second parameter "projectAlreadySelected": the caller selected the project just before the build.
# time of the last install that finished, to know which built libraries and programs an incremental install replaces
ots_mpd_last_install_stamp() {
	echo "$Base/build/.ots_mpd_last_install"
}
# Built libraries (*.so) and programs (ELF executables) that are newer than the last finished install
ots_mpd_binaries_to_install() {
	local builtFile
	[ -e "$(ots_mpd_last_install_stamp)" ] || { echo "(no record of the last install)"; return; }
	find "$Base/build" -newer "$(ots_mpd_last_install_stamp)" -type f \( -name '*.so' -o -perm -u+x \) 2>/dev/null |
		while read -r builtFile; do
			[ "$(head -c 4 "$builtFile" 2>/dev/null | tail -c 3)" == "ELF" ] && echo "$builtFile"
		done
}

# Warn when ots of this area is running and the install replaces libraries or programs that the running processes
#	have loaded: they can crash, and on NFS the install can wait for minutes until the other hosts let go of the files.
#	A full install replaces all of them; an incremental install only the ones built since the last install.
#	A running ots script rewrites Data_<subsystem>/ServiceData/StartOTS_action_<host>.cmd about every second.
ots_mpd_install_warn_if_ots_running() {
	local installMode="$1"
	local now actionFile subsystem host runningList="" replacedBinaries="" hostsOfSubsystem
	local -A runningHosts=()
	now=$(date +%s)
	for actionFile in "$Base"/Data_*/ServiceData/StartOTS_action_*.cmd; do
		[ -e "$actionFile" ] || continue
		[[ "$actionFile" == *"/StartOTS_action_quit.cmd" ]] && continue
		[ $(( now - $(stat -c %Y "$actionFile" 2>/dev/null || echo 0) )) -le 10 ] || continue
		subsystem="${actionFile%/ServiceData/*}"
		subsystem="${subsystem##*/Data_}"
		host="${actionFile##*/StartOTS_action_}"
		host="${host%.cmd}"
		host="${host%%.*}"
		host="${host%-data}"
		[[ " $runningList " == *" $subsystem "* ]] || runningList="$runningList $subsystem"
		[[ " ${runningHosts[$subsystem]} " == *" $host "* ]] || runningHosts[$subsystem]="${runningHosts[$subsystem]} $host"
	done
	[ -z "$runningList" ] && return 0
	if [ "$installMode" == "incremental" ]; then
		replacedBinaries="$(ots_mpd_binaries_to_install)"
		[ -z "$replacedBinaries" ] && return 0 #only scripts, web pages, fcl, ...: nothing that is loaded
		replacedBinaries=" ($(echo "$replacedBinaries" | sed "s#^$Base/build/##" | cut -d/ -f1 | sort -u | tr '\n' ' ' | sed 's/ $//'))"
	else
		replacedBinaries=" (full install: all packages)"
	fi
	echo -e "\033[0;31mWARNING: ots is running. The install replaces libraries and programs$replacedBinaries that the" \
		"running processes have loaded (they can crash), and it can wait for minutes until the other hosts let go of the" \
		"files. Running ots areas and their hosts:"
	for subsystem in $runningList; do
		hostsOfSubsystem="$(echo ${runningHosts[$subsystem]} | tr ' ' '\n' | sort -u | tr '\n' ' ')"
		printf "  %-10s %s\n" "$subsystem" "$hostsOfSubsystem"
	done
	echo "To stop them (the same as 'ots -k' in each area), then wait about 10 s:"
	echo "  for s in$runningList; do echo KILL_ALL > $Base/Data_\$s/ServiceData/StartOTS_action_quit.cmd; done"
	echo -e "Or press Ctrl-C now and install ('mi') the next time ots is stopped.\033[0m"
}

ots_mpd_install() {
	local installMode="${1:-full}"
	local projectAlreadySelected="$2"
	local installStatus
	if [ "$installMode" == "incremental" ] && [ -e "$(ots_mpd_install_pending_marker)" ]; then
		echo "The last install did not finish; doing a full install."
		installMode="full"
	fi
	if [ "$installMode" == "incremental" ] && [ "$(ots_incremental_method)" != "direct-cmake" ] && \
		   ! ots_mpd_install_has_incremental; then
		echo "This spack-mpd has no 'spack mpd install --incremental'; doing a full install."
		installMode="full"
	fi
	ots_mpd_install_warn_if_ots_running "$installMode"
	touch "$(ots_mpd_install_pending_marker)"
	if [ "$installMode" == "incremental" ] && [ "$(ots_incremental_method)" == "direct-cmake" ]; then
		otsMpdInstallDescription="cmake --install for each package (direct-cmake)"
		echo "$otsMpdInstallDescription for $Base"
		ots_mpd_install_direct 2>&1 | ots_mpd_install_output_filter
		installStatus=${PIPESTATUS[0]}
	else
		local installOption=""
		otsMpdInstallDescription="spack mpd install"
		if [ "$installMode" == "incremental" ]; then
			installOption="--incremental"
			otsMpdInstallDescription="spack mpd install --incremental ($(ots_incremental_method))"
		fi
		echo "$otsMpdInstallDescription for $Base"
		if [ "$projectAlreadySelected" != "projectAlreadySelected" ] || ! ots_incremental_method_is_lean; then
			ots_mpd_select_project
		fi
		# PYTHONUNBUFFERED: spack is Python, which buffers its output into a pipe (stdbuf does not change that), so the
		#	'Installing <package>' lines would only show up in chunks. OTS_INSTALL_VERBOSE=1 adds 'spack -v', which also
		#	shows the output of the cmake install steps (every installed file).
		( cd "$Base" && PYTHONUNBUFFERED=1 stdbuf -oL spack ${OTS_INSTALL_VERBOSE:+-v} mpd install $installOption 2>&1 ) | \
			ots_mpd_install_output_filter
		# the install status is lost in the filters; a failed install leaves the package prefixes with old libraries
		installStatus=${PIPESTATUS[0]}
	fi
	if [ $installStatus -ne 0 ]; then
		echo -e "\033[0;31mERROR: '$otsMpdInstallDescription' failed (status $installStatus); the installed libraries are old" \
			"(run 'spack mpd install' in $Base to see the error).\033[0m"
	else
		rm -f "$(ots_mpd_install_pending_marker)"
		touch "$(ots_mpd_last_install_stamp)"
	fi
	return $installStatus
}
# full install by hand
unalias mi 2>/dev/null
mi() {
	date;
	get_lock && {
	ots_mpd_install
	date;
	rel_lock;
	} || { echo status=$?;
	echo -e "$(date +%d%h%y.%T) setup_ots.sh:${LINENO} | \t ERROR! Another user appears to be compiling. Only one user is allowed to compile at a time in each source area.."; }
} #end mi

# seconds spent in each stage of mb / ml, to compare the methods of OTS_INCREMENTAL_METHOD
ots_mpd_print_stage_times() {
	echo "Stage times: select project $((buildStartTime - start_time)) s, build $((installStartTime - buildStartTime)) s," \
		"install $((end_time - installStartTime)) s ($otsMpdInstallDescription)"
}
unalias mb 2>/dev/null
mb() {
	date;
	get_lock && {
	trap 'rm -f "$lockfile"; echo removing lockfile' RETURN
	trap 'rm -f "$lockfile"; echo SIGINT; return 0' SIGINT # may need to be 'exit 0'???
	start_time=$(date +%s);
	# spack find | grep gcc;

	# Temporary file to store processed build output
	temp_file=$(mktemp)

	# Run spack mpd build with tee to process output via sed, display, and save to a temp file
	ots_mpd_select_project
	buildStartTime=$(date +%s);
	PYTHONUNBUFFERED=1 stdbuf -oL spack mpd build $(ots_mpd_generator_option) -j$CETPKG_J 2>&1 | ots_mpd_build_output_filter "$temp_file"

	# Read temp file into variable for further checks
	build_output=$(cat "$temp_file")
	rm "$temp_file"  # Clean up the temporary file

	installStartTime=$(date +%s);
	otsMpdInstallDescription="skipped"
	# Check if the build failed based on specific error message
	if ots_mpd_build_failed; then
		echo "Build failed! Skipping spack mpd install."
	elif ots_mpd_build_did_nothing; then
		echo "Nothing was compiled. Skipping spack mpd install."
	else
		# Only run install if build succeeded
		ots_mpd_install incremental projectAlreadySelected

		#only run warn check if build succeeded
		if [ $CHECK_GIT_REPO_STATUS == 1 ]; then
			echo -e "$(date +%d%h%y.%T) setup_ots.sh:${LINENO} |  \t Will report a warning if any uncommitted code found..."
			UpdateOTS.sh --warnfast 2>&1 >/dev/null
			echo #to get back to terminal
		fi
	fi


	end_time=$(date +%s);
	date;
	delta_time=$((end_time - start_time));
	fractional_minutes=$(echo "scale=1; $delta_time / 60" | bc);
	echo "Full time: $delta_time seconds or $fractional_minutes minutes";
	ots_mpd_print_stage_times
	rel_lock;
	trap - RETURN
	trap - SIGINT
	} || { echo status=$?;
	echo -e "$(date +%d%h%y.%T) setup_ots.sh:${LINENO} | \t ERROR! Another user appears to be compiling. Only one user is allowed to compile at a time in each source area.."; }
} #end mb

unalias ml 2>/dev/null
ml() {
	date;
	get_lock && {
	trap 'rm -f $lockfile; echo removing lockfile' RETURN
	trap 'rm -f $lockfile; echo SIGINT; return 0' SIGINT # may need to be 'exit 0'???
	start_time=$(date +%s);
	# spack find | grep gcc;

	# Temporary file to store processed build output
	temp_file=".ml_log.txt"

	# Run spack mpd build with tee to process output via sed, display, and save to a temp file
	ots_mpd_select_project
	buildStartTime=$(date +%s);
	PYTHONUNBUFFERED=1 stdbuf -oL spack mpd build $(ots_mpd_generator_option) -j$CETPKG_J 2>&1 | ots_mpd_build_output_filter "$temp_file"

	# Read temp file into variable for further checks
	build_output=$(cat "$temp_file")
	# rm "$temp_file"  # Clean up the temporary file

	installStartTime=$(date +%s);
	otsMpdInstallDescription="skipped"
	# Check if the build failed based on specific error message
	if ots_mpd_build_failed; then
		echo "Build failed! Skipping spack mpd install."
	elif ots_mpd_build_did_nothing; then
		echo "Nothing was compiled. Skipping spack mpd install."
	else
		# Only run install if build succeeded
		ots_mpd_install incremental projectAlreadySelected
	fi

	end_time=$(date +%s);
	date;
	delta_time=$((end_time - start_time));
	fractional_minutes=$(echo "scale=1; $delta_time / 60" | bc);
	echo "Full time: $delta_time seconds or $fractional_minutes minutes"
	ots_mpd_print_stage_times
	less $temp_file
	rm "$temp_file"  # Clean up the temporary file
	rel_lock;
	trap - RETURN
	trap - SIGINT
	} || { echo status=$?;
	echo -e "$(date +%d%h%y.%T) setup_ots.sh:${LINENO} | \t ERROR! Another user appears to be compiling. Only one user is allowed to compile at a time in each source area.."; }
} #end ml

unalias mz 2>/dev/null
mz() {
	date;
	get_lock && {
	trap 'rm -f $lockfile; echo removing lockfile' RETURN
	trap 'rm -f $lockfile; echo SIGINT; return 0' SIGINT # may need to be 'exit 0'???
	start_time=$(date +%s);
	rm -rf $SCRIPT_DIR/local/install
	# spack find | grep gcc;

	# Temporary file to store processed build output
	temp_file=$(mktemp)

	# Run spack mpd build with tee to process output via sed, display, and save to a temp file
	ots_mpd_select_project
	# clear the project build area first, as the otsdaq-demo quick-start mz does
	( cd "$Base" && spack mpd z )
	PYTHONUNBUFFERED=1 stdbuf -oL spack mpd build $(ots_mpd_generator_option) --clean -j$CETPKG_J 2>&1 | ots_mpd_build_output_filter "$temp_file"

	# Read temp file into variable for further checks
	build_output=$(cat "$temp_file")
	rm "$temp_file"  # Clean up the temporary file

	# Check if the build failed based on specific error message
	if ots_mpd_build_failed; then
		echo "Build failed! Skipping spack mpd install."
	else
		# Only run install if build succeeded
		ots_mpd_install
	fi

	end_time=$(date +%s);
	date;
	delta_time=$((end_time - start_time));
	fractional_minutes=$(echo "scale=1; $delta_time / 60" | bc);
	echo "Full time: $delta_time seconds or $fractional_minutes minutes"
	rel_lock;
	trap - RETURN
	trap - SIGINT
	} || { echo status=$?;
	echo -e "$(date +%d%h%y.%T) setup_ots.sh:${LINENO} | \t ERROR! Another user appears to be compiling. Only one user is allowed to compile at a time in each source area.."; }
} #end mz
alias mz_package='spack concretize --force && spack install && mz'

unalias mz_uc &> /dev/null
mz_uc() {
	echo "May work better in a new terminal!"
	spack env deactivate

	# Spack 1.1 selects a project by its top-level directory (the area) and keeps the selection per working directory,
	# so stay in the area for the whole sequence; older Spack selects by project name
	local startDirectory="$PWD"
	if ots_spack_is_1_1; then
		cd "$Base" && spack mpd select . 2>/dev/null; mpd_select_status=$?
	else
		spack mpd select tdaq-develop 2>/dev/null; mpd_select_status=$?
	fi
	if [ $mpd_select_status -eq 0 ]; then
		echo "tdaq-develop activated."
	else
		echo "Failed to activate tdaq-develop!"
		cd "$startDirectory"
		return 1
	fi

	spack mpd refresh --force && \
	spack env activate tdaq-develop && \
	mz
	# the refresh can give the packages new hashes (e.g. after adding a package to srcs/); mz installs with
	#	'spack mpd install', which registers the new installs with Spack so the environment view links to them
	local mzUcStatus=$?
	cd "$startDirectory"
	return $mzUcStatus
} #end mz_uc
export -f mz_uc

alias ots_diff="git --no-pager diff --ignore-all-space --color=always | less -R" #to see git changes without consuming console scroll space
alias ots_warn='UpdateOTS.sh --warn 1>/dev/null' #to see local git changes on demand
alias ots_warn_fast='UpdateOTS.sh --warnfast 1>/dev/null' #to see local git changes on demand

echo -e "$(date +%d%h%y.%T) ots_compile_aliases.sh:${LINENO} |  \t  "
echo -e "$(date +%d%h%y.%T) ots_compile_aliases.sh:${LINENO} |  \t      setup_ots.sh creates some compiling aliases for you:"
echo -e "$(date +%d%h%y.%T) ots_compile_aliases.sh:${LINENO} |  \t     ---------------"
echo -e "$(date +%d%h%y.%T) ots_compile_aliases.sh:${LINENO} |  \t            mb                             ### for incremental build"
echo -e "$(date +%d%h%y.%T) ots_compile_aliases.sh:${LINENO} |  \t            mz                             ### for clean build"
echo -e "$(date +%d%h%y.%T) ots_compile_aliases.sh:${LINENO} |  \t            mi                             ### for full install (register packages with Spack) without building"
echo -e "$(date +%d%h%y.%T) ots_compile_aliases.sh:${LINENO} |  \t            ml                             ### for incremental build into less for searchable errors, in order from the top"
echo -e "$(date +%d%h%y.%T) ots_compile_aliases.sh:${LINENO} |  \t            mz_package                     ### for clean build after modifying spack packages"
echo -e "$(date +%d%h%y.%T) ots_compile_aliases.sh:${LINENO} |  \t            mz_uc                          ### for clean build after updating adding/removing repos in srcs/ area"
echo -e "$(date +%d%h%y.%T) ots_compile_aliases.sh:${LINENO} |  \t     ---------------"
echo -e "$(date +%d%h%y.%T) ots_compile_aliases.sh:${LINENO} |  \t  "
