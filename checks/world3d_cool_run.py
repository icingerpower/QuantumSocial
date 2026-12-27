"""Run one local check at a time in a CPU-limited user service on Linux."""
import fcntl
import os
from pathlib import Path
import signal
import subprocess
import sys
import time


def sensor_paths():
    zones = Path('/sys/class/thermal').glob('thermal_zone*')
    paths = [zone / 'temp' for zone in zones if (zone / 'type').read_text().strip() == 'x86_pkg_temp']
    if not paths:
        raise RuntimeError('No CPU package temperature sensor found. Check not started.')
    return paths


def temperature(sensors):
    readings = [float(path.read_text()) / 1000 for path in sensors]
    if not all(0 < value < 150 for value in readings):
        raise RuntimeError('Invalid CPU temperature reading')
    return max(readings)


def monitor(job, sensors, unit):
    frozen = False
    resume_after = 0
    while job.poll() is None:
        value = temperature(sensors)
        if value >= 90:
            resume_after = time.monotonic() + 10
        if not frozen and value >= 76:
            transition = 'freeze'
        elif frozen and value < 67 and time.monotonic() >= resume_after:
            transition = 'thaw'
        else:
            time.sleep(.2)
            continue
        result = subprocess.run(['systemctl', '--user', transition, unit])
        if result.returncode:
            if job.poll() is None:
                raise RuntimeError('Cannot change test service state. Stopping this check.')
            break
        frozen = transition == 'freeze'
        print(f'CPU {value:.0f}°C, check {"paused" if frozen else "resumed"}', file=sys.stderr, flush=True)
    return job.wait()


def main(command):
    if not command:
        raise SystemExit('Usage: python3 checks/world3d_cool_run.py COMMAND [ARG ...]')
    sensors = sensor_paths()
    with (Path(os.environ['XDG_RUNTIME_DIR']) / 'quantumsocial-stage-check.lock').open('w') as lock:
        fcntl.flock(lock, fcntl.LOCK_EX)
        while temperature(sensors) >= 67:
            time.sleep(3)
        # Keep the whole process tree together, including Chromium and FFmpeg.
        unit = f'qs-3d-check-{os.getpid()}.service'
        args = ['systemd-run', '--user', '--quiet', '--wait', '--collect', '--same-dir', '--pipe',
                '--expand-environment=no',
                '--unit=' + unit, '-p', 'CPUQuota=15%', '-p', 'Nice=19', '-p', 'MemoryMax=1700M',
                '-E', 'OPENBLAS_NUM_THREADS=1', '-E', 'OMP_NUM_THREADS=1', '-E', 'PATH=' + os.environ['PATH'],
                'taskset', '-c', str(max(os.sched_getaffinity(0))), *command]
        job = subprocess.Popen(args, start_new_session=True)
        try:
            return monitor(job, sensors, unit)
        finally:
            # A terminal or supervising service can kill systemd-run before the
            # transient unit exits. Never leave that unit running unmonitored.
            if job.poll() != 0:
                subprocess.run(['systemctl', '--user', 'stop', unit], stderr=subprocess.DEVNULL)
                job.wait()


if __name__ == '__main__':
    # Let the finally block stop the isolated service when the terminal closes.
    for signum in (signal.SIGHUP, signal.SIGTERM):
        signal.signal(signum, lambda n, frame: sys.exit(128 + n))
    sys.exit(main(sys.argv[1:]))
