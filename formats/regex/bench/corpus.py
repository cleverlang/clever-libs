#!/usr/bin/env python3
"""The benchmark corpora, deterministic: from a cleverlang checkout at a pinned commit
(`git show`, so the working tree's state does not matter) and from seeded generators.

    bench/corpus.py OUTDIR [CLEVERLANG] [COMMIT]

  prose   the Markdown files (English technical prose), sorted by path, 1.5 MiB
  code    .clvr and .lean sources, sorted by path, 4 MiB
  json    .json files, sorted by path, 2 MiB
  logs    4 MiB of synthetic web-server log lines (seed 1): timestamps, levels, IPv4
          addresses, e-mail addresses, URLs, hex ids, key=value pairs
  random  4 MiB of uniformly random bytes (seed 2)
  uni     4 MiB of synthetic multilingual UTF-8 (seed 3): sentences of common words in
          English, Russian, Greek, Chinese, Japanese, Hindi, Arabic and accented Latin, with
          native digits, emoji, dates and e-mail addresses
  ru, zh  2 MiB of synthetic Russian (seed 4) and Chinese (seed 5) the same way

Prints each file's SHA-256 so a run's log pins its inputs.
"""
import hashlib, os, random, subprocess, sys

out = sys.argv[1]
lang = sys.argv[2] if len(sys.argv) > 2 else os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "cleverlang")
commit = sys.argv[3] if len(sys.argv) > 3 else "2dc97bc7"
os.makedirs(out, exist_ok=True)
MiB = 1 << 20


def from_repo(suffixes, size):
    files = subprocess.run(["git", "-C", lang, "ls-tree", "-r", "--name-only", commit],
                           capture_output=True, text=True, check=True).stdout.split()
    buf = bytearray()
    for f in sorted(files):
        if f.endswith(suffixes):
            buf += subprocess.run(["git", "-C", lang, "show", f"{commit}:{f}"], capture_output=True, check=True).stdout
            if len(buf) >= size:
                break
    return bytes(buf[:size])


def logs(size):
    r = random.Random(1)
    first = ["alice", "bob", "carol", "dave", "erin", "frank", "grace", "heidi", "ivan", "judy", "mallory", "oscar"]
    last = ["smith", "jones", "lee", "kim", "garcia", "chen", "patel", "nguyen", "muller", "rossi"]
    hosts = ["example.com", "mail.example.org", "corp.test", "users.example.net", "dev.local"]
    paths = ["/api/v1/users", "/api/v1/orders", "/static/app.js", "/login", "/search", "/api/v2/items", "/health"]
    levels = ["INFO", "INFO", "INFO", "DEBUG", "WARN", "ERROR"]
    msgs = ["request served", "cache miss", "retrying upstream", "connection reset by peer", "timeout after 30s",
            "user logged in", "permission denied", "slow query detected", "warning: deprecated endpoint"]
    lines = []
    total = 0
    while total < size:
        ts = f"2026-{r.randint(1, 12):02d}-{r.randint(1, 28):02d}T{r.randint(0, 23):02d}:{r.randint(0, 59):02d}:{r.randint(0, 59):02d}.{r.randint(0, 999):03d}Z"
        ip = ".".join(str(r.randint(1, 254)) for _ in range(4))
        email = f"{r.choice(first)}.{r.choice(last)}{r.randint(1, 99)}@{r.choice(hosts)}"
        path = f"{r.choice(paths)}/{r.randint(1, 99999)}"
        status = r.choice([200, 200, 200, 201, 204, 301, 304, 400, 403, 404, 500, 503])
        line = (f"{ts} {r.choice(levels):5} [worker-{r.randint(0, 31):02d}] {ip} - {email} "
                f"\"{r.choice(['GET', 'POST', 'PUT', 'DELETE'])} {path}?page={r.randint(1, 50)} HTTP/1.1\" {status} "
                f"{r.randint(100, 99999)} 0x{r.getrandbits(32):08x} https://{r.choice(hosts)}{r.choice(paths)} "
                f"req_id={r.getrandbits(48):012x} duration={r.randint(1, 3000)}ms msg=\"{r.choice(msgs)}\"\n")
        lines.append(line)
        total += len(line)
    return "".join(lines).encode()[:size]


# Multilingual text (seeded, synthetic: sentences of common words of each language, so
# every script's letters, case pairs, digits, spaces and punctuation occur as in prose; the
# words are real, the sentences are not). Truncated at a character boundary.
WORDS = {
    "en": "the of and to in is that it was for on are as with his they at be this from have or by one had not but what all were when we there can an your which their said if do will each about how up out them then she many some so these would other into has more her two like him see time could no make than first been its who now people my made over did down only way find use may water long little very after words called just where most know Sherlock Holmes Watson Moriarty Baker Street London".split(),
    "ru": "и в не на я быть он с что а по это она этот к но они мы как из у который то за свой весь год от так о для ты же все тот мочь вы человек такой его сказать только или ещё бы себя один как уже до время если сам когда другой вот говорить наш мой знать стать при чтобы дело жизнь кто первый очень два день её новый рука даже во со раз где там под можно ну какой после их работа без самый потом надо хотеть ли слово идти большой должен место иметь ничто Шерлок Холмс Ватсон Мориарти Лондон Бейкер стрит улица дом письмо доктор".split(),
    "el": "και το να του η της με που ο την για δεν στο σε τα θα από των τι είναι ένα στην αλλά αυτό ήταν μου τον μια στη ότι πως έχει όταν μας αν οι τους σου ή πολύ μόνο αυτή εγώ ακόμα τώρα εδώ εκεί κάτι όλα σήμερα Σέρλοκ Χολμς Γουάτσον Μοριάρτι Λονδίνο Αθήνα σίσυφος θάλασσα ουρανός ήλιος".split(),
    "zh": "的 一 是 不 了 在 人 有 我 他 这 个 们 中 来 上 大 为 和 国 地 到 以 说 时 要 就 出 会 可 也 你 对 生 能 而 子 那 得 于 着 下 自 之 年 过 发 后 作 里 用 道 行 所 然 家 种 事 成 方 多 经 么 去 法 学 如 都 同 现 当 没 动 面 起 看 定 天 分 还 进 好 小 部 其 些 主 样 理 心 她 本 前 开 但 因 只 从 想 实 夏洛克 福尔摩斯 华生 莫里亚蒂 伦敦 贝克街 侦探 医生".split(),
    "ja": "の に は を た が で て と し れ さ ある いる も する から な こと として い や れる など なっ ない この ため その あっ よう また もの という あり まで られ なる へ か だ これ によって により おり より による ず なり られる において ば なかっ なく しかし について せ だっ その後 できる それ シャーロック ホームズ ワトソン ロンドン 探偵 事件 東京 日本語".split(),
    "hi": "के है में की और से को एक पर यह भी कि था नहीं हैं कर लिए गया ने तो हो जो इस किया वह साथ हुए होने बाद तक अपने उन कहा दिया रहे गई इसके करने उनके वाले कुछ अब बहुत शेरलॉक होम्स वॉटसन लंदन जासूस डॉक्टर".split(),
    "ar": "في من على أن إلى عن مع هذا كان التي الذي ما لا هذه قد بين كل عند بعد أو ثم حتى إذا لم وقد كانت شيرلوك هولمز واتسون لندن المحقق الطبيب".split(),
    "eu": "café naïve résumé façade élève déjà über straße größe schön fünf mädchen año niño señor mañana corazón cidade não coração łódź żółć český příliš žluťoučký".split(),
}
EMOJI = ["😀", "😂", "👍", "🦀", "🎉", "🔥", "✨", "🙏", "❤️", "👨‍👩‍👧"]
DIGITS = {"ar": "٠١٢٣٤٥٦٧٨٩", "hi": "०१२३४५६७८९"}


def sentence(r, lang):
    words = WORDS[lang]
    n = r.randint(4, 16)
    ws = [r.choice(words) for _ in range(n)]
    if lang in ("en", "ru", "el", "eu"):
        ws[0] = ws[0][:1].upper() + ws[0][1:]
    if r.random() < 0.15:
        d = DIGITS.get(lang, "0123456789")
        ws.insert(r.randrange(len(ws) + 1), "".join(r.choice(d) for _ in range(r.randint(1, 4))))
    if r.random() < 0.08:
        ws.insert(r.randrange(len(ws) + 1), r.choice(EMOJI))
    sep = "" if lang in ("zh", "ja") and r.random() < 0.7 else " "
    end = {"zh": "。", "ja": "。", "hi": "।", "ar": "."}.get(lang, r.choice([".", ".", ".", "!", "?"]))
    return sep.join(ws) + end


def multilingual(seed, size, langs, weights):
    r = random.Random(seed)
    out, total = [], 0
    while total < size:
        lang = r.choices(langs, weights)[0]
        para = " ".join(sentence(r, lang) for _ in range(r.randint(1, 5)))
        if r.random() < 0.05:
            para += f" {r.randint(1900, 2026)}-{r.randint(1, 12):02d}-{r.randint(1, 28):02d}"
        if r.random() < 0.04:
            para += f" {r.choice(['ivan', 'maria', 'chen', 'yuki', 'anna'])}.{r.choice(['petrov', 'li', 'sato', 'kumar'])}@example.org"
        out.append(para + "\n")
        total += len(out[-1].encode())
    data = "".join(out).encode()[:size]
    return data.decode("utf-8", errors="ignore").encode()


corpora = {
    "prose": from_repo((".md",), 3 * MiB // 2),
    "code": from_repo((".clvr", ".lean"), 4 * MiB),
    "json": from_repo((".json",), 2 * MiB),
    "logs": logs(4 * MiB),
    "random": random.Random(2).randbytes(4 * MiB),
    # mixed scripts: English, Russian, Greek, Chinese, Japanese, Hindi, Arabic, accented Latin
    "uni": multilingual(3, 4 * MiB, ["en", "ru", "el", "zh", "ja", "hi", "ar", "eu"], [30, 20, 10, 12, 8, 8, 6, 6]),
    "ru": multilingual(4, 2 * MiB, ["ru"], [1]),
    "zh": multilingual(5, 2 * MiB, ["zh"], [1]),
}
for name, data in corpora.items():
    with open(os.path.join(out, name), "wb") as f:
        f.write(data)
    print(f"{hashlib.sha256(data).hexdigest()}  {name} ({len(data)} bytes)")
