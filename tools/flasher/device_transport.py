"""Shared ESP32-S3 ROM-loader transport used by firmware and map updates."""
from contextlib import contextmanager

class EspToolTransport:
    """One serial/esptool command adapter shared by firmware and map-data writes.

    Port discovery and USB service commands remain separate control-plane
    operations. All ROM-loader read/write commands use this adapter so baud,
    VID hint, chip selection, reset policy and error handling stay consistent.
    """

    def __init__(self, flasher_api, manifest, port, baud, vid_hint=None, *, keep_uart_session=False):
        self.flasher = flasher_api
        self.manifest = manifest
        self.port = str(port)
        self.baud = int(baud)
        self.vid_hint = vid_hint
        self.keep_uart_session = keep_uart_session
        self.write_attempted = False
        self._loader = None
        self._base = flasher_api.global_argv(
            manifest, self.port, self.baud, vid_hint=vid_hint)

    def argv(self, after=None):
        if after is None:
            return list(self._base)
        return self._base[:-2] + ["--after", str(after)]

    @contextmanager
    def session(self):
        try:
            yield self
            if self._loader is not None:
                from esptool import reset_chip
                reset_chip(self._loader, "watchdog-reset")
        finally:
            if self._loader is not None:
                self._loader._port.close()
                self._loader = None

    def can_restart(self):
        return self._loader is not None and self._loader.CHIP_NAME == "ESP32-S3"

    def restart_without_write(self):
        if self._loader is not None:
            from esptool import reset_chip
            reset_chip(self._loader, "watchdog-reset")
        else:
            self.run_checked(self.argv(after="watchdog-reset") + ["flash-id"], "Перезапуск ПДА")

    def select_write_baud(self, baud):
        # The CLI gets an external stub, so only its loader can change the line rate.
        if self._loader is None:
            raise RuntimeError("Нет активной UART-сессии")
        if baud != self.baud:
            self._loader.change_baud(baud)
            self.baud = baud

    def _start_uart(self, port):
        from esptool import detect_chip, run_stub

        before = self._base[self._base.index("--before") + 1]
        self._loader = detect_chip(port, baud=115200, connect_mode=before)
        if self._loader.CHIP_NAME != "ESP32-S3":
            raise ValueError(f"Вместо ESP32-S3 обнаружен {self._loader.CHIP_NAME}.")
        self._loader = run_stub(self._loader)
        if not self._loader.IS_STUB:
            raise ValueError("ESP32-S3 не запустил загрузчик esptool.")
        if self.baud != 115200:
            self._loader.change_baud(self.baud)

    def confirm_map_rom(self, link):
        """Take ownership of the verified HZSC UART without reopening DTR/RTS."""
        try:
            if (self._loader is not None or self.write_attempted or not self.keep_uart_session
                    or self.port != link.port or self.baud != 115200
                    or self._base[self._base.index("--before") + 1] != "no-reset"):
                raise ValueError("Порт или режим загрузчика карты не совпадает с выбранным.")
            self._start_uart(link)
            print("ROM ESP32-S3 и загрузчик esptool подтверждены.")
        except (RuntimeError, OSError) as error:
            print(f"Синхронизация ROM · {type(error).__name__} · {error}")
            raise RuntimeError(
                f"Загрузчик ESP32-S3 не ответил на {self.port}. Проверь USB-C и нажми RESET "
                "для возврата в HorizonOS, если ПДА не запустился."
            ) from error
        finally:
            # Once identified, session() owns the loader and its serial handle.
            if self._loader is None:
                link.close()

    def run(self, argv):
        argv = list(argv)
        if any(action in argv for action in ("write-flash", "erase-flash", "erase-region")):
            self.write_attempted = True
        if not self.keep_uart_session:
            return self.flasher.run_esptool(argv)
        if self._loader is None:
            self._start_uart(self.port)
        # Reuse the same serial connection and baud across read/patch/write/verify.
        # Only the outer session reboots, once full verification has succeeded.
        argv[argv.index("--before") + 1] = "no-reset"
        argv[argv.index("--after") + 1] = "no-reset-stub"
        argv[argv.index("--baud") + 1] = "115200"
        # An external ESPLoader still runs the CLI stub setup unless asked
        # to keep the supplied object as-is.
        argv.insert(0, "--no-stub")
        return self.flasher.run_esptool(argv, esp=self._loader)

    def run_checked(self, argv, stage):
        code, error = self.run(argv)
        if error or code != 0:
            raise RuntimeError(f"{stage}: {error or 'esptool код ' + str(code)}")
        return True

