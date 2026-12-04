"""Read temporary SDK data only from non-public GitHub draft releases."""
import base64
import hashlib
import json
import os
from pathlib import Path
import subprocess


def draft(reference):
    reference = str(reference)
    if not reference.isdecimal():
        raise RuntimeError('Private SDK release ID must be numeric')
    endpoint = 'repos/' + os.environ['GITHUB_REPOSITORY'] + '/releases/' + reference
    result = subprocess.run(['gh', 'api', endpoint], capture_output=True, text=True)
    if result.returncode:
        raise RuntimeError('Unable to read private SDK input')
    value = json.loads(result.stdout)
    if value['draft'] is not True:
        raise RuntimeError('SDK input must remain a private draft')
    return json.loads(value['body'])


if __name__ == '__main__':
    meta = draft(os.environ['SDK_INPUT_RELEASE'])
    if meta.get('format') != 'sdk-draft-chunks-v1':
        raise RuntimeError('Unexpected private SDK input format')
    expected = os.environ['SDK_INPUT_SHA256'].lower()
    if meta['sha256'] != expected or not 1 <= len(meta['chunks']) <= 600:
        raise RuntimeError('Invalid private SDK manifest')
    parts = []
    for index, tag in enumerate(meta['chunks']):
        item = draft(tag)
        if item.get('index') != index or item.get('format') != 'sdk-draft-chunk-v1':
            raise RuntimeError('Invalid SDK chunk ordering')
        parts.append(item['data'])
    data = base64.b64decode(''.join(parts), validate=True)
    if len(data) > 32 * 1024 * 1024 or hashlib.sha256(data).hexdigest() != expected:
        raise RuntimeError('SDK archive checksum/size validation failed')
    Path('NukeSDK.zip').write_bytes(data)
    print('Private SDK archive reconstructed and SHA256 verified.')
