// 使用 clang-format 格式化自研 C++ 源码（跳过 core/third_party）。
// 用法：bun run scripts/format.ts [--check]

import { readdir } from "node:fs/promises";
import { extname, join, resolve } from "node:path";

const repoRoot = resolve(import.meta.dir, "..");
const targetDirs = [
    "core/include",
    "core/src",
    "platforms",
    "tests",
];
const extensions = new Set([".hpp", ".cpp"]);

async function collectFiles(dir: string, out: string[]): Promise<void> {
    const entries = await readdir(dir, { withFileTypes: true });
    for (const entry of entries) {
        const fullPath = join(dir, entry.name);
        if (entry.isDirectory()) {
            await collectFiles(fullPath, out);
        } else if (entry.isFile() && extensions.has(extname(entry.name))) {
            out.push(fullPath);
        }
    }
}

async function main(): Promise<void> {
    const checkOnly = Bun.argv.includes("--check");
    const files: string[] = [];
    for (const rel of targetDirs) {
        await collectFiles(join(repoRoot, rel), files);
    }
    files.sort();

    if (files.length === 0) {
        console.log("未找到待格式化的 C++ 源码文件。");
        return;
    }

    const args = checkOnly
        ? ["clang-format", "--dry-run", "--Werror", ...files]
        : ["clang-format", "-i", ...files];

    const proc = Bun.spawn(args, {
        cwd: repoRoot,
        stdout: "inherit",
        stderr: "inherit",
    });
    const code = await proc.exited;
    if (code !== 0) {
        process.exit(code);
    }

    console.log(
        checkOnly
            ? `格式检查通过（共 ${files.length} 个文件）。`
            : `已格式化 ${files.length} 个自研 C++ 源码文件。`,
    );
}

await main();
