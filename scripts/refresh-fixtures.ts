// 从 npm registry 机械拉取 @kuro-bridge/protocol 金样本并同步至 tests/fixtures/v<major>.<minor>/。
// 用法：bun run scripts/refresh-fixtures.ts [version]

import { mkdir, readdir, readFile, rm } from "node:fs/promises";
import { join, resolve } from "node:path";

const repoRoot = resolve(import.meta.dir, "..");
const versionsHeader = join(
    repoRoot,
    "core/include/kurobridge/purebe/core/protocol/protocol_versions.hpp",
);
const fixturesRoot = join(repoRoot, "tests/fixtures");

async function readProtocolVersion(): Promise<string> {
    const cliVersion = Bun.argv[2];
    if (cliVersion && cliVersion.trim().length > 0) {
        return cliVersion.trim();
    }
    const content = await readFile(versionsHeader, "utf8");
    const match = content.match(/kProtocolVersion\s*=\s*"([^"]+)"/);
    if (!match?.[1]) {
        throw new Error(`无法从 ${versionsHeader} 解析 kProtocolVersion`);
    }
    return match[1];
}

function toMinorDir(version: string): string {
    const parts = version.split(".");
    if (parts.length < 2) {
        throw new Error(`非法语义版本号: ${version}`);
    }
    return `v${parts[0]}.${parts[1]}`;
}

async function main(): Promise<void> {
    const version = await readProtocolVersion();
    const minorDir = toMinorDir(version);
    const tarballUrl = `https://registry.npmjs.org/@kuro-bridge/protocol/-/protocol-${version}.tgz`;

    console.log(`正在拉取 @kuro-bridge/protocol@${version} ...`);
    const response = await fetch(tarballUrl);
    if (!response.ok) {
        throw new Error(
            `下载失败 (${response.status}): ${tarballUrl}。请先确认 Protocol 已发版并发布至 npm。`,
        );
    }

    const tempDir = join(repoRoot, ".cache/fixtures-tmp");
    const tgzPath = join(tempDir, `protocol-${version}.tgz`);
    await rm(tempDir, { recursive: true, force: true });
    await mkdir(tempDir, { recursive: true });
    await Bun.write(tgzPath, await response.arrayBuffer());

    const extract = Bun.spawnSync(["tar", "-xzf", tgzPath, "-C", tempDir], {
        stdout: "inherit",
        stderr: "inherit",
    });
    if (extract.exitCode !== 0) {
        throw new Error(`解压失败，退出码: ${extract.exitCode}`);
    }

    const extractedFixtures = join(tempDir, "package/fixtures", minorDir);
    const targetDir = join(fixturesRoot, minorDir);

    // 清理陈旧 v* 目录
    await mkdir(fixturesRoot, { recursive: true });
    for (const entry of await readdir(fixturesRoot, { withFileTypes: true })) {
        if (entry.isDirectory() && entry.name.startsWith("v")) {
            await rm(join(fixturesRoot, entry.name), { recursive: true, force: true });
        }
    }

    await copyDirRecursive(extractedFixtures, targetDir);

    await rm(tempDir, { recursive: true, force: true });
    console.log(`金样本已刷新至 tests/fixtures/${minorDir}/`);
}

async function copyDirRecursive(srcDir: string, dstDir: string): Promise<void> {
    await mkdir(dstDir, { recursive: true });
    for (const entry of await readdir(srcDir, { withFileTypes: true })) {
        const src = join(srcDir, entry.name);
        const dst = join(dstDir, entry.name);
        if (entry.isDirectory()) {
            await copyDirRecursive(src, dst);
        } else if (entry.isFile()) {
            await Bun.write(dst, Bun.file(src));
        }
    }
}

await main();
