"""Run ForgeCAD on NVIDIA with a temporary PowerMizer performance request."""

import ctypes
import os
import signal
import subprocess
import sys


class PowerMizerMode(ctypes.Structure):
    _fields_ = [
        ("current", ctypes.c_uint),
        ("requested", ctypes.c_uint),
        ("supported", ctypes.c_uint),
    ]


def info(message):
    print(f"ForgeCAD NVIDIA: {message}", file=sys.stderr, flush=True)


def checked(nvml, operation, *args):
    status = getattr(nvml, operation)(*args)
    if status:
        error = nvml.nvmlErrorString(status).decode()
        raise RuntimeError(f"{operation}: {error}")


def mode(nvml, device):
    value = PowerMizerMode()
    checked(nvml, "nvmlDeviceGetPowerMizerMode_v1", device, ctypes.byref(value))
    return value


def set_mode(nvml, device, requested):
    value = PowerMizerMode(requested=requested)
    checked(nvml, "nvmlDeviceSetPowerMizerMode_v1", device, ctypes.byref(value))


def run(command, environment):
    with subprocess.Popen(command, env=environment) as child:
        def forward(signum, _frame):
            if child.poll() is None:
                child.send_signal(signum)

        signals = (signal.SIGINT, signal.SIGTERM, signal.SIGHUP)
        previous = {sig: signal.signal(sig, forward) for sig in signals}
        try:
            status = child.wait()
            return status if status >= 0 else 128 - status
        finally:
            for sig, handler in previous.items():
                signal.signal(sig, handler)


def run_with_power_mizer(nvml, command, environment):
    count = ctypes.c_uint()
    try:
        checked(nvml, "nvmlDeviceGetCount_v2", ctypes.byref(count))
    except (AttributeError, RuntimeError) as error:
        info(str(error))
        return run(command, environment)
    if count.value == 0:
        return run(command, environment)

    environment.update(
        __NV_PRIME_RENDER_OFFLOAD="1",
        __GLX_VENDOR_LIBRARY_NAME="nvidia",
        __VK_LAYER_NV_optimus="NVIDIA_only",
        VK_LOADER_DRIVERS_SELECT="*nvidia*",
    )
    if count.value != 1:
        info("PRIME attivo. PowerMizer richiede una sola GPU NVIDIA rilevata.")
        return run(command, environment)

    device = ctypes.c_void_p()
    maximum = 1  # NVML_POWER_MIZER_MODE_PREFER_MAXIMUM_PERFORMANCE
    restore = None
    try:
        try:
            checked(nvml, "nvmlDeviceGetHandleByIndex_v2", 0, ctypes.byref(device))
            original = mode(nvml, device)
            if not original.supported & (1 << maximum):
                raise RuntimeError("profilo Prestazioni GPU non disponibile")
            if original.current != maximum:
                set_mode(nvml, device, maximum)
                restore = original.current
            if mode(nvml, device).current == maximum:
                info("PRIME e PowerMizer Prestazioni attivi.")
            else:
                info("PRIME attivo. Il driver non ha confermato PowerMizer Prestazioni.")
        except (AttributeError, RuntimeError) as error:
            info(f"PRIME attivo. {error}")
        return run(command, environment)
    finally:
        if restore is not None:
            try:
                if mode(nvml, device).current == maximum:
                    set_mode(nvml, device, restore)
                    info(f"PowerMizer ripristinato ({mode(nvml, device).current}).")
            except (AttributeError, RuntimeError) as error:
                info(f"Ripristino PowerMizer: {error}")


def main(command):
    if not command:
        return 2
    environment = os.environ.copy()
    try:
        nvml = ctypes.CDLL("libnvidia-ml.so.1")
        nvml.nvmlErrorString.restype = ctypes.c_char_p
        checked(nvml, "nvmlInit_v2")
    except (OSError, AttributeError, RuntimeError):
        return run(command, environment)
    try:
        return run_with_power_mizer(nvml, command, environment)
    finally:
        nvml.nvmlShutdown()


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
