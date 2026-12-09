#!/usr/bin/env python3
"""Explicit, non-destructive repair of pioarduino's private Python environment.

Run with the SAME Python as build.bat. Never removes packages, firmware or data.
The old penv is renamed, not deleted. Package installation output is not hidden.
"""
import argparse
from datetime import datetime, timezone
import os
from pathlib import Path
import subprocess
import sys


def run(command, **kwargs):
    print('$ ' + subprocess.list2cmdline([str(c) for c in command]), flush=True)
    subprocess.run([str(c) for c in command], check=True, **kwargs)


def core_directory(python):
    # Respect PLATFORMIO_CORE_DIR and PIO's configuration rather than assuming C:\Users.
    command = [python, '-c', 'from platformio.project.config import ProjectConfig; print(ProjectConfig.get_instance().get("platformio", "core_dir"))']
    result = subprocess.run(command, check=True, capture_output=True, text=True)
    lines = result.stdout.strip().splitlines()
    if not lines or not lines[-1].strip():
        raise RuntimeError('PlatformIO did not report its core directory')
    return Path(lines[-1].strip()).expanduser().resolve()


def repair(core, python, constraints):
    core = Path(core).resolve()
    constraints = Path(constraints).resolve()
    if not constraints.is_file():
        raise RuntimeError(f'Нет constraints: {constraints}')
    if not core.is_dir():
        raise RuntimeError(f'Каталог PlatformIO не существует: {core}')
    penv = core / 'penv'
    if penv.is_symlink():
        raise RuntimeError(f'Отказ изменять penv-ссылку: {penv}')
    backup = None
    if penv.exists():
        # Never overwrite an earlier backup, including on repeated invocation.
        stamp = datetime.now(timezone.utc).strftime('%Y%m%d-%H%M%S-%f')
        backup = core / ('penv.before-horizon-' + stamp)
        if backup.exists():
            raise RuntimeError(f'Резервная копия уже существует: {backup}')
        penv.rename(backup)
        print(f'Старое окружение сохранено: {backup}', flush=True)
    env = os.environ.copy()
    env['PIP_CONSTRAINT'] = str(constraints)
    env['UV_CONSTRAINT'] = str(constraints)
    try:
        run([python, '-m', 'venv', penv], env=env)
        executable = penv / ('Scripts/python.exe' if os.name == 'nt' else 'bin/python')
        run([executable, '-m', 'ensurepip', '--upgrade'], env=env)
        # pioarduino supplies the platformio module; do not install both distributions
        # into this same environment. Preserve SCons compatibility with the pinned platform.
        run([executable, '-m', 'pip', 'install', '--disable-pip-version-check',
             'pioarduino==6.1.19', 'uv>=0.1.0', 'click>=8.0.4,<8.4'], env=env)
        run([executable, '-m', 'uv', '--version'], env=env)
        run([executable, '-m', 'platformio', '--version'], env=env)
        run([executable, '-m', 'pip', 'check'], env=env)
    except (OSError, subprocess.CalledProcessError):
        print('Восстановление НЕ завершено. Настоящая ошибка команды показана выше.', file=sys.stderr)
        if backup:
            print(f'Старое окружение не удалено: {backup}', file=sys.stderr)
        raise
    print('Окружение восстановлено. Закройте это окно и снова запустите build.bat.')
    print('Firmware, пакеты PlatformIO и данные устройства не изменялись.')
    return backup


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--recreate', action='store_true',
                        help='явно разрешить перенос старого penv в резервную копию')
    args = parser.parse_args(argv)
    if not args.recreate:
        parser.error('Для восстановления запустите с --recreate. Старый penv будет сохранён.')
    try:
        core = core_directory(sys.executable)
        print(f'Python: {sys.executable}\nPlatformIO core: {core}')
        constraints = Path(__file__).resolve().parents[2] / 'fw/pio-constraints.txt'
        repair(core, sys.executable, constraints)
    except (OSError, RuntimeError, subprocess.CalledProcessError) as exc:
        print(f'ОШИБКА: {exc}', file=sys.stderr)
        return 1
    return 0


if __name__ == '__main__':
    sys.exit(main())
