"""Shared ESP32-S3 ROM-loader transport used by firmware and map updates."""

class EspToolTransport:
    """One serial/esptool command adapter shared by firmware and map-data writes.

    Port discovery and USB service commands remain separate control-plane
    operations. All ROM-loader read/write commands use this adapter so baud,
    VID hint, chip selection, reset policy and error handling stay consistent.
    """

    def __init__(self, flasher_api, manifest, port, baud, vid_hint=None):
        self.flasher = flasher_api
        self.manifest = manifest
        self.port = str(port)
        self.baud = int(baud)
        self.vid_hint = vid_hint
        self._base = flasher_api.global_argv(
            manifest, self.port, self.baud, vid_hint=vid_hint)

    def argv(self, after=None):
        if after is None:
            return list(self._base)
        return self._base[:-2] + ["--after", str(after)]

    def run(self, argv):
        runner = getattr(self.flasher, "run_esptool_resilient", self.flasher.run_esptool)
        return runner(list(argv))

    def run_checked(self, argv, stage):
        code, error = self.run(argv)
        if error or code != 0:
            raise RuntimeError(f"{stage}: {error or 'esptool код ' + str(code)}")
        return True

