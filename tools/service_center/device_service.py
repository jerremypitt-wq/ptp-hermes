"""Shared background worker and event protocol for Service Center device operations.

Both firmware flashing and map deployment use the same stdout bridge, worker
lifecycle, exception reporting and GUI queue contract:
    ("log", text), ("stage", text), ("progress", value), ("done", ok, message)
"""
import sys
import threading
import traceback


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
