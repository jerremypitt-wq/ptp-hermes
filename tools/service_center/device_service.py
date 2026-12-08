"""Shared background worker and event protocol for Service Center device operations.

Both firmware flashing and map deployment use the same stdout bridge, worker
lifecycle, exception reporting and GUI queue contract:
    ("log", text), ("stage", text), ("progress", value), ("done", ok, message)
"""
import sys
import threading
import traceback

from .protocol_v2 import (
    ServiceClient, ServiceProtocolError, STATUS_BUSY, STATUS_INVALID_STATE,
)


class QueueWriter:
    """File-like stdout/stderr sink that forwards text to the GUI queue."""

    def __init__(self, events):
        self.events = events

    def write(self, text):
        if text:
            self.events.put(("log", str(text)))
        return len(text or "")

    def flush(self):
        pass


def resolve_serial_port(choice, auto_value, list_ports, auto_pick, parse_vid):
    """Resolve the selected GUI port once for every device operation.

    Returns (device, vid, note). Raises ValueError before any worker is started
    when the selection is invalid or automatic discovery cannot find a port.
    """
    if choice == auto_value:
        ports, error = list_ports()
        if error:
            raise ValueError(error)
        port, note = auto_pick(ports)
        if not port:
            raise ValueError(
                "Не найдено COM-портов. Проверь USB-C платы, кабель с данными "
                "и драйвер USB-UART (CH340/CP210x), если он используется."
            )
        selected = next((item for item in (ports or []) if item.device == port), None)
        return port, selected.vid if selected is not None else None, note
    port = (choice or "").split(" ", 1)[0].strip()
    if not port:
        raise ValueError("Выбери COM-порт в главном окне.")
    return port, parse_vid(choice), ""


class DeviceWorker(threading.Thread):
    """Common worker lifecycle for one exclusive device operation."""

    def __init__(self, events):
        super().__init__(daemon=True)
        self.events = events
        self.q = events

    def go(self):
        raise NotImplementedError("device worker must implement go()")

    def error_text(self, error):
        return str(error)

    def fail(self, message):
        self._result = (False, str(message))

    def run(self):
        old_out, old_err = sys.stdout, sys.stderr
        result = None
        self._result = None
        sys.stdout = sys.stderr = QueueWriter(self.events)
        try:
            result = self.go()
        except Exception as error:  # noqa: BLE001 - all operation failures reach the UI
            self.events.put(("log", traceback.format_exc()))
            result = (False, self.error_text(error))
        finally:
            sys.stdout, sys.stderr = old_out, old_err
        # Completion is queued only after stdout/stderr are restored, so the
        # UI cannot start another device operation while this worker owns them.
        result = result if result is not None else self._result
        if result is not None:
            ok, message = result
            self.events.put(("done", bool(ok), str(message)))



def _open_usb_service_port(port):
    """Open native USB Serial/JTAG without toggling DTR/RTS reset lines."""
    import serial

    link = serial.Serial()
    try:
        link.port = port
        link.baudrate = 115200
        link.timeout = 0.12
        link.write_timeout = 1.0
        link.dsrdtr = False
        link.rtscts = False
        link.dtr = False
        link.rts = False
        link.open()
        return link
    except Exception:
        try:
            link.close()
        except Exception:
            pass
        raise


def probe_device_info(port, timeout=1.5):
    """Negotiate HZSC/2 and read the running device identity."""
    link = None
    try:
        link = _open_usb_service_port(port)
        link.reset_input_buffer()
        client = ServiceClient(link, timeout=max(0.2, float(timeout)))
        client.negotiate()
        return client.identify()
    except Exception:
        return None
    finally:
        if link is not None:
            try:
                link.close()
            except Exception:
                pass


def request_rom_download(port, timeout=2.5):
    """Ask the running firmware to enter ESP32-S3 ROM download mode over USB J2."""
    import time

    link = None
    try:
        link = _open_usb_service_port(port)
        link.reset_input_buffer()
        client = ServiceClient(link, timeout=max(0.5, float(timeout)))
        client.negotiate()
        client.enter_rom_boot(timeout=max(0.5, float(timeout)))
        # Firmware flushes the framed acknowledgement before its 120 ms restart.
        time.sleep(0.25)
        return True
    except Exception:
        return False
    finally:
        if link is not None:
            try:
                link.close()
            except Exception:
                pass


def apply_rank_permissions(port, masks, timeout=25.0):
    """Apply the active profile's four rank permission masks over HZSC/2.

    The operation is idempotent, so it is safe to retry while USB CDC
    re-enumerates after a firmware flash. Non-transient device rejections fail
    immediately instead of consuming the full retry window.
    """
    import time

    if not isinstance(masks, (tuple, list)) or len(masks) != 4:
        raise ValueError("Для игровых прав нужны четыре маски 0..15")
    if any(isinstance(value, bool) or not isinstance(value, int) or
           value < 0 or value > 0x0F for value in masks):
        raise ValueError("Для игровых прав нужны четыре маски 0..15")

    deadline = time.monotonic() + max(1.0, float(timeout))
    while time.monotonic() < deadline:
        link = None
        try:
            link = _open_usb_service_port(port)
            link.reset_input_buffer()
            remaining = max(0.1, deadline - time.monotonic())
            client = ServiceClient(link, timeout=min(1.5, remaining))
            client.negotiate()
            client.set_rank_permissions(masks)
            return True
        except ServiceProtocolError as error:
            if error.status not in {STATUS_BUSY, STATUS_INVALID_STATE}:
                return False
        except (TimeoutError, OSError):
            pass
        except Exception:
            return False
        finally:
            if link is not None:
                try:
                    link.close()
                except Exception:
                    pass

        remaining = deadline - time.monotonic()
        if remaining <= 0:
            break
        time.sleep(min(0.25, remaining))
    return False




def apply_profile_bundle(port, bundle, timeout=25.0):
    """Apply one validated HZDP dossier bundle over the running USB service."""
    import time

    bundle = bytes(bundle)
    if len(bundle) < 10 or len(bundle) > 12288 or bundle[:4] != b"HZDP":
        raise ValueError("Некорректный пакет профиля")
    deadline = time.monotonic() + max(1.0, float(timeout))
    while time.monotonic() < deadline:
        link = None
        try:
            link = _open_usb_service_port(port)
            link.reset_input_buffer()
            remaining = max(0.1, deadline - time.monotonic())
            client = ServiceClient(link, timeout=min(2.0, remaining))
            client.negotiate()
            client.identify()
            client.set_profile_bundle(bundle)
            return True
        except ServiceProtocolError as error:
            if error.status not in {STATUS_BUSY, STATUS_INVALID_STATE}:
                return False
        except (TimeoutError, OSError):
            pass
        except Exception:
            return False
        finally:
            if link is not None:
                try:
                    link.close()
                except Exception:
                    pass

        remaining = deadline - time.monotonic()
        if remaining <= 0:
            break
        time.sleep(min(0.25, remaining))
    return False
