"""Read-only feature evidence for the official IME. No private user data needed."""
from pathlib import Path
import re
import sys
import zipfile

def markers(data):
    return set(re.findall(rb'[ -~]{6,}', data))

def compare(directory, apk):
    win = markers((directory / 'ImeService.exe').read_bytes())
    settings = markers((directory / 'DoubaoIme.Settings.ViewModels.dll').read_bytes())
    with zipfile.ZipFile(apk) as archive:
        shell = markers(archive.read('lib/arm64-v8a/libshell.so'))
        keyboard = markers(archive.read('lib/arm64-v8a/libkeyboard.so'))
    shared = win & shell
    print('Shared complete ASCII strings (including non-engine strings):', len(shared))
    for feature, token in [
        ('Phrase dictionary', b'CommonPhraseDictPack'),
        ('Phrase limit', b'local_insert_limit'),
        ('Phrase sync', b'CommonPhraseSyncTaskManager'),
        ('Pinyin', b'CreateLattice failed (kPinYin26Key)'),
        ('Shuangpin', b'CreateLattice failed (kShuangPin26Key)'),
        ('Local ranking', b'DeepFM local ranking'),
        ('Cloud ranking', b'DeepFM local/cloud ranking'),
        ('Candidate pinning', b'candidate_pin_delete'),
    ]:
        print(feature, sum(token in line for line in shared))
    for name, data, token in [
        ('Windows trigger field', settings, b'get_InputCode'),
        ('Windows trigger preview', settings, b'PreviewInputCodeAsync'),
        ('Windows phrase association', win, b'common_phrase_association_item'),
        ('Android phrase input', keyboard, b'input code:{}'),
        ('Android candidate snapshot', keyboard, b'CandidateBarSnapshot'),
    ]:
        print(name, any(token in line for line in data))

if __name__ == '__main__':
    compare(Path(sys.argv[1]), Path(sys.argv[2]))
