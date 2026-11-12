import fs from 'node:fs';
import path from 'node:path';
import os from 'node:os';
import {spawnSync} from 'node:child_process';
import {fileURLToPath} from 'node:url';

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..');
const output = path.resolve(process.argv[2] || fs.mkdtempSync(path.join(os.tmpdir(), 'start-shortcuts-')));
fs.mkdirSync(output, {recursive: true});
const source = fs.readFileSync(path.join(root, 'start-everything.wh.cpp'), 'utf8');
function part(first, last) {
    const start = source.indexOf(first);
    const end = source.indexOf(last, start + first.length);
    if (start < 0 || end < 0) throw Error('Missing production boundary: ' + first);
    return source.slice(start, end);
}
const code = 'namespace apps {\n' +
    part('inline bool IsShellShortcut(', 'inline std::wstring ResolveLnkTarget(') + '}\n' +
    part('HRESULT ExecuteSearchShell(', '// Opens a folder window with the file selected') +
    part('void LaunchAppAsync(', '// ---------------------------------------------------------------------------\n// Calculator');
const cpp = path.join(output, 'shortcut-launch.cpp');
const exe = path.join(output, 'shortcut-launch.exe');
fs.writeFileSync(cpp, fs.readFileSync(path.join(root, 'tests/shortcut-launch.cpp'), 'utf8')
    .replace('// PRODUCTION_SHORTCUT_LAUNCH', () => code));
const compiler = process.env.CXX || 'C:/Program Files/Windhawk/Compiler/bin/clang++.exe';
const options = {encoding: 'utf8', windowsHide: true, timeout: 60000,
    env: {...process.env, TEMP: output, TMP: output}};
const build = spawnSync(compiler, ['--target=x86_64-w64-mingw32', '-std=c++23', '-O2', '-static', '-municode',
    cpp, '-o', exe, '-lole32', '-loleaut32', '-lshell32', '-luuid', '-lruntimeobject'], options);
if (build.status !== 0) throw Error((build.stdout || '') + (build.stderr || '') + String(build.error || ''));
const run = spawnSync(exe, [output, ...process.argv.slice(3)], options);
const log = (run.stdout || '') + (run.stderr || '') + String(run.error || '');
fs.writeFileSync(path.join(output, 'results.log'), log);
process.stdout.write(log);
process.exitCode = run.status ?? 1;
