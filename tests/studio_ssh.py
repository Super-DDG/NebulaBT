"""Real OpenSSH client, isolated loopback SSH fixture and the native C++ host."""

import asyncio
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

import asyncssh

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "studio"))
from connections import Device, upstream


async def test():
    client_key = asyncssh.generate_private_key("ssh-ed25519")
    host_key = asyncssh.generate_private_key("ssh-ed25519")

    class TestServer(asyncssh.SSHServer):
        def public_key_auth_supported(self):
            return True

        def validate_public_key(self, username, key):
            return username == "robot" and key == client_key.convert_to_public()

        def connection_requested(self, dest_host, dest_port, orig_host, orig_port):
            return dest_host == "127.0.0.1" and dest_port == 8765

    async with asyncssh.listen(
        "127.0.0.1", 0, server_factory=TestServer, server_host_keys=[host_key]
    ) as server:
        with tempfile.TemporaryDirectory() as directory:
            folder = Path(directory)
            port = server.get_port()
            (folder / "known_hosts").write_bytes(
                f"[127.0.0.1]:{port} ".encode() + host_key.export_public_key()
            )
            client_key.write_private_key(folder / "identity")
            (folder / "identity").chmod(0o600)
            (folder / "config").write_text(f"""Host test-device
  HostName 127.0.0.1
  Port {port}
  IdentitiesOnly yes
  IdentityFile {folder}/identity
  UserKnownHostsFile {folder}/known_hosts
""")
            ssh = shutil.which("ssh")
            wrapper = folder / "ssh"
            wrapper.write_text(f'#!/bin/sh\nexec "{ssh}" -F "{folder}/config" "$@"\n')
            wrapper.chmod(0o700)
            os.environ["PATH"] = directory + os.pathsep + os.environ["PATH"]
            with subprocess.Popen(
                [sys.argv[1]], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True
            ) as runtime:
                try:
                    url = runtime.stdout.readline().strip()
                    device = Device.parse({"host": "robot@test-device", "url": url})

                    def receive():
                        with upstream(device) as response:
                            assert response.status == 200
                            assert response.readline().startswith(b"id: ")
                            assert b"Conveyor" in response.readline()

                    await asyncio.get_running_loop().run_in_executor(None, receive)
                    assert runtime.poll() is None
                    runtime.stdin.close()
                    assert runtime.wait(timeout=5) == 0
                finally:
                    if runtime.poll() is None:
                        runtime.kill()


asyncio.run(test())
print("SSH Studio passed")
