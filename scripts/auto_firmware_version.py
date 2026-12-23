import subprocess
import datetime
import os
import tempfile

Import("env")

def get_firmware_specifier_build_flag():
    # Released images follow the gemilaimate-v* tags: the update check compares this version with the manifest.
    released = env["PIOENV"].startswith("display") or env["PIOENV"] in ("compact-standalone", "compact-standalone-8m", "controller")
    patterns = ["gemilaimate-v*", "v*"] if released else ["v*"]
    build_version = ""
    for pattern in patterns:
        ret = subprocess.run(["git", "describe", "--tags", "--dirty", "--match", pattern],
                             capture_output=True, text=True)
        if ret.returncode == 0:
            build_version = ret.stdout.strip().removeprefix("gemilaimate-")
            break
    build_flag = "#define BUILD_GIT_VERSION \"" + build_version + "\""
    print ("Build version: " + build_version)
    return build_flag

def get_time_specifier_build_flag():
    build_timestamp = datetime.datetime.now(datetime.timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ")
    build_flag = "#define BUILD_TIMESTAMP \"" + build_timestamp + "\""
    print ("Build date: " + build_timestamp)
    return build_flag

content = (
    '#pragma once\n' +
    '#ifndef GIT_VERSION_H\n' +
    '#define GIT_VERSION_H\n' +
    get_firmware_specifier_build_flag() + '\n' +
    get_time_specifier_build_flag() + '\n'
    '#endif\n'
)

# Write to a unique temp file and swap it in atomically, so a build running in
# parallel in the same workspace never reads a truncated version.h.
fd, tmp_path = tempfile.mkstemp(dir='src', prefix='version.h.', suffix='.tmp')
try:
    with os.fdopen(fd, 'w') as f:
        f.write(content)
    os.replace(tmp_path, 'src/version.h')
except BaseException:
    os.unlink(tmp_path)
    raise
