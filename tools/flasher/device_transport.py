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
        self._map_link = None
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
        link = self._map_link
        return (self._loader is not None and self._loader.CHIP_NAME == "ESP32-S3"
                and (link is None or (link.is_open and link.port == self.port and self._loader._port is link)))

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

    def map_identity(self):
        """Only the verified HZSC handle is eligible. Never log the base MAC."""
        link = self._map_link
        if (self.write_attempted or self._loader is None or link is None or not link.is_open
                or link.port != self.port or self._loader._port is not link
                or self._loader.CHIP_NAME != "ESP32-S3" or not self._loader.IS_STUB):
            raise ValueError("Потеряно соединение с подтверждённым ПДА. Запись запрещена.")
        identity = self._loader.read_mac()
        if not identity or len(identity) != 6 or bytes(identity) in (bytes(6), b"\xff" * 6):
            raise ValueError("Не удалось проверить идентификатор ПДА. Запись запрещена.")
        return bytes(identity)

    def recover_map_read(self, identity):
        """A failed streaming read can leave the stub waiting for a block ACK."""
        from esptool.reset import ClassicReset

        link = self._map_link
        if (self.write_attempted or self.vid_hint != self.flasher.VID_CH340 or
                self.manifest.get("panel") != "50" or link is None or not link.is_open
                or link.port != self.port or self._loader is None or self._loader._port is not link):
            raise ValueError("Невозможно повторить чтение на том же порту. Запись запрещена.")
        # Keep this exact handle. Neither port discovery nor a reset strategy
        # which reopens a disconnected COM is safe here.
        self._loader = None
        try:
            link.baudrate = self.baud = 115200
            ClassicReset(link, reset_delay=0.5).reset()
            if not link.is_open or link.port != self.port:
                raise ValueError("Соединение с ПДА потеряно.")
            link.reset_input_buffer()
            self._start_uart(link, expected_identity=identity)
            if self.map_identity() != identity:
                raise ValueError("Идентификатор ПДА изменился. Запись запрещена.")
        except Exception:
            self._loader = None
            if link.is_open:
                link.close()
            raise

    def _start_uart(self, port, expected_identity=None):
        from esptool import detect_chip, run_stub

        before = self._base[self._base.index("--before") + 1]
        self._loader = detect_chip(port, baud=115200, connect_mode=before)
        if self._loader.CHIP_NAME != "ESP32-S3":
            raise ValueError(f"Вместо ESP32-S3 обнаружен {self._loader.CHIP_NAME}.")
        if expected_identity is not None and (self._loader._port is not port or
                                               bytes(self._loader.read_mac() or ()) != expected_identity):
            raise ValueError("После сброса обнаружен другой ПДА. Запись запрещена.")
        self._loader = run_stub(self._loader)
        if not self._loader.IS_STUB:
            raise ValueError("ESP32-S3 не запустил загрузчик esptool.")
        if self.baud != 115200:
            self._loader.change_baud(self.baud)

    def _prepare_ch340_map_rom(self, link, manual_boot):
        """Try SYNC before detect_chip, which closes the handle on a sync timeout."""
        from esptool.reset import ClassicReset
        from esptool.targets.esp32s3 import ESP32S3ROM
        from esptool.util import FatalError

        # Only the generic ROM SYNC command is sent here. detect_chip still has
        # to identify the target before any stub, table or filesystem access.
        probe = ESP32S3ROM(link, baud=115200)

        def silent():
            for _ in range(3):
                probe.flush_input()
                try:
                    probe.sync()
                except FatalError as error:
                    if "no serial data received" not in str(error).casefold():
                        # Boot chatter, a partial frame or any other reply should
                        # go through normal non-resetting chip detection.
                        return False
                else:
                    return False
            return True

        if not silent():
            return
        if not link.is_open or link.port != self.port:
            raise ValueError("Соединение с подтверждённым ПДА потеряно.")
        print(f"{self.port} · после READY нет ответа ROM. Однократный вход через DTR/RTS CH340K.")
        # reset() uses the current handle directly. The strategy's __call__
        # can reopen the port after a disconnect, which must never happen here.
        ClassicReset(link, reset_delay=0.5).reset()
        if silent() and manual_boot is not None:
            if not manual_boot(self.port):
                raise ValueError("Вход в загрузчик отменён. Для возврата в Horizon OS нажми RESET.")
            if not link.is_open or link.port != self.port:
                raise ValueError("Соединение с подтверждённым ПДА потеряно.")
            print(f"{self.port} · проверка ROM после ручного входа BOOT/RESET.")

    def confirm_map_rom(self, link, *, manual_boot=None):
        """Take ownership of the verified HZSC UART without reopening DTR/RTS."""
        try:
            if (self._loader is not None or self.write_attempted or not self.keep_uart_session
                    or self.port != link.port or not link.is_open or self.baud != 115200
                    or self.manifest.get("panel") != "50"
                    or self._base[self._base.index("--before") + 1] != "no-reset"):
                raise ValueError("Порт или режим загрузчика карты не совпадает с выбранным.")
            if self.vid_hint == self.flasher.VID_CH340:
                self._prepare_ch340_map_rom(link, manual_boot)
            self._start_uart(link)
            self._map_link = link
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

