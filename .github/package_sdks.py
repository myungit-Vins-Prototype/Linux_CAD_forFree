"""Install verified OIDN and CUDA SDKs into the ephemeral package workspace."""
import hashlib
import json
import os
from pathlib import Path
import subprocess
import zipfile
import shutil


def download(url, digest):
    dest = Path(url.split('/')[-1])
    subprocess.run(['curl', '-fsSL', '--retry', '3', url, '-o', str(dest)], check=True)
    if hashlib.sha256(dest.read_bytes()).hexdigest() != digest:
        raise RuntimeError(f'Invalid SHA256 for {dest}')
    return dest


def unpack(archive, directory):
    directory.mkdir(exist_ok=True)
    if archive.suffix == '.zip':
        with zipfile.ZipFile(archive) as z:
            z.extractall('sdk-extract')
            folder = Path('sdk-extract') / z.namelist()[0].split('/')[0]
            shutil.copytree(folder, directory, dirs_exist_ok=True)
    else:
        subprocess.run(['tar', 'xf', str(archive), '--strip-components=1', '-C', str(directory)], check=True)


system = os.environ['RUNNER_OS']
platform, digest = {
    'Windows': ('x64.windows.zip', 'f11f91bc072a5e3a564515724cb72ab8fcfbc445c84a84c197ff9b16cc01396f'),
    'Linux': ('x86_64.linux.tar.gz', '743c3e2aff8c220d5d70fe6cb970fb3d36f2702d2693c61d1d148e404cf37cd6'),
    'macOS': ('arm64.macos.tar.gz', '98e0aca8e7ab69e9f4f0191582a500fd8b0d9085d68662f18ab6469e934a6efd')
}[system]
unpack(download('https://github.com/RenderKit/oidn/releases/download/v2.5.1/oidn-2.5.1.' + platform, digest), Path('oidn'))
if system == 'macOS':
    raise SystemExit(0)

base = 'https://developer.download.nvidia.com/compute/cuda/redist/'
if system == 'Windows':
    # 12.9 is the last toolkit supporting native Maxwell binaries (Quadro M2200).
    version = '12.9.1'
    digest = '8335301010b0023ee1ff61eb11e2600ca62002d76780de4089011ad77e0c7630'
    components = ['cuda_nvcc', 'cuda_cudart', 'cuda_cccl']
else:
    version = '13.5.0'
    digest = '401529e951b845788177f999c0756c520c4d0db1cd4cd05c0a295e331884b596'
    components = ['cuda_nvcc', 'cuda_cudart', 'cccl', 'cuda_crt', 'libnvvm', 'cuda_culibos', 'cuda_tileiras']
manifest = json.loads(download(base + 'redistrib_' + version + '.json', digest).read_bytes())
root = Path('cuda').resolve()
for name in components:
    component = manifest[name][system.lower() + '-x86_64']
    unpack(download(base + component['relative_path'], component['sha256']), root)
if system == 'Linux':
    (root / 'lib64').symlink_to('lib')
