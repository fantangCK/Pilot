"""Prepare an offline FX30 pilot.conf copy; never write to the card."""
import argparse
from pathlib import Path
import re

if __package__:
    from . import local_paths as paths
else:
    import local_paths as paths


def cache_config(source, policy):
    # Mirror patch/pilot_entry.c: literal false disables all internal copies.
    if len(source) > 511 or b'\0' in source or source.startswith(b'\xef\xbb\xbf'):
        raise ValueError('unsupported pilot.conf size or encoding')
    if policy not in ('default', 'off'):
        names = policy.split(',')
        if (len(set(names)) != len(names) or len(policy) > 255 or
                not all(re.fullmatch(r'pilot_[a-z0-9_]{1,54}\.so', name) for name in names)):
            raise ValueError('expected default, off or comma-separated pilot_*.so filenames')
    kept = []
    seen = False
    for line in source.splitlines(keepends=True):
        if line.startswith(b'no_internal='):
            if seen:
                raise ValueError('duplicate no_internal directive')
            seen = True
        else:
            kept.append(line)
    result = b''.join(kept)
    if policy != 'default':
        nl = b'\r\n' if b'\r\n' in source else b'\n'
        if result and not result.endswith(b'\n'):
            result += nl
        result += b'no_internal=' + (b'false' if policy == 'off' else policy.encode('ascii')) + nl
    if len(result) > 511:
        raise ValueError('updated pilot.conf exceeds the Core reader limit')
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('policy', help='default, off, or a replacement exclusion list: pilot_grid.so,pilot_monitor.so')
    source = parser.add_mutually_exclusive_group(required=True)
    source.add_argument('--existing', type=Path, help='path to the original pilot.conf')
    source.add_argument('--new', action='store_true', help='only when the card has no pilot.conf')
    args = parser.parse_args()
    try:
        data = b''
        if args.existing:
            if args.existing.name.lower() != 'pilot.conf' or not args.existing.is_file():
                raise ValueError('expected an existing pilot.conf')
            with args.existing.open('rb') as stream:
                data = stream.read(512)
        result = cache_config(data, args.policy)
        dest = paths.allocate_run(paths.checked('build', 'staging', 'sd_cache')) / 'pilot.conf'
        with dest.open('xb') as stream:
            stream.write(result)
        print(dest)
    except (OSError, ValueError) as error:
        parser.error(str(error))


if __name__ == '__main__':
    main()
