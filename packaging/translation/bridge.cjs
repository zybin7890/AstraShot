// SPDX-License-Identifier: LicenseRef-AGPL-3.0-or-later-NC-NoRust-MITNC-1.0
// Minimal UTF-8 adapter for the unmodified BrowserMT worker. No remote registry.
'use strict';

const { readFileSync, existsSync } = require('node:fs');
const { join } = require('node:path');
const { pathToFileURL } = require('node:url');
const vm = require('node:vm');

const pairs = [
    ['en', 'zh', 'English', 'Chinese', ['srcvocab.enzh.spm', 'trgvocab.enzh.spm']],
    ['zh', 'en', 'Chinese', 'English', ['vocab.zhen.spm']]
].map(([from, to, source, target, vocabs]) => {
    const pair = from + to;
    const folder = join(__dirname, 'models', 'astra-' + pair + '-base');
    const files = ['model.' + pair + '.intgemm.alphas.bin', 'lex.50.50.' + pair + '.s2t.bin', ...vocabs];
    return {from, to, source, target, id: from + '-' + to + '-base', paths: files.map(f => join(folder, f))};
});

async function engine() {
    const file = name => join(__dirname, 'worker', name);
    const run = name => vm.runInContext(readFileSync(file(name), 'utf8'), context, {filename: name});
    const wasm = file('bergamot-translator-worker.wasm');
    // Supply just the worker APIs needed to load the adjacent, fixed WASM file.
    const context = vm.createContext({
        URL, TextDecoder, TextEncoder, performance, setTimeout, clearTimeout,
        self: {
            location: pathToFileURL(file('translator-worker.js')),
            addEventListener() {},
            importScripts(name) {
                if (name !== 'bergamot-translator-worker.js') throw Error('Unexpected script');
                run(name);
            },
            fetch(url) {
                if (url.href !== pathToFileURL(wasm).href) throw Error('Only local WASM is permitted');
                return new Response(readFileSync(wasm), {headers: {'Content-Type': 'application/wasm'}});
            }
        }
    });
    run('translator-worker.js');
    const worker = vm.runInContext('worker', context);
    await worker.initialize({cacheSize: 0});
    return worker;
}

async function main(args) {
    const models = pairs.filter(pair => pair.paths.every(existsSync));
    if (args.length === 1 && args[0] === '-l') {
        for (const model of models)
            console.log(model.source + '-' + model.target + ' type: base version: 2; To invoke do -m ' + model.id);
        return;
    }
    const model = models.find(m => m.id === args[1]);
    if (args.length !== 2 || args[0] !== '-m' || !model)
        throw Error('Use -l or -m en-zh-base / zh-en-base');
    process.stdin.setEncoding('utf8');
    let input = '';
    for await (const part of process.stdin) input += part;
    if (!input.trim()) return;

    const worker = await engine();
    const [weights, shortlist, ...vocabs] = model.paths.map(path => readFileSync(path));
    worker.loadTranslationModel(model, {model: weights, shortlist, vocabs});
    const lines = input.replace(/\r\n?/g, '\n').replace(/\n$/, '').split('\n');
    for (const line of lines) {
        if (line.trim()) {
            const [res] = worker.translate({models: [model], texts: [{text: line, html: false}]});
            process.stdout.write(res.target.text);
        }
        process.stdout.write('\n');
    }
}

main(process.argv.slice(2)).catch(error => {
    console.error(error.message);
    process.exitCode = 1;
});
