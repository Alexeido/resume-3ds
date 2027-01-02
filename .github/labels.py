"""Labels the issues by themselves: 3DS or PC, which kind, and if a program sent them.
What an issue says was written by anybody: here it is only compared, never run or printed.

    python3 .github/labels.py NUMBER     one issue (GITHUB_REPOSITORY and GH_TOKEN, as in Actions)
    python3 .github/labels.py all        every issue without labels
    python3 .github/labels.py test"""
import json, os, re, subprocess, sys

ALL = {  # name: colour, description
    "🎮 3DS": ("1FD6C0", "On the console"),
    "🎮 New 3DS": ("159C8C", "New 3DS, New 3DS XL or New 2DS XL"),
    "🎮 Old 3DS": ("8FE3D8", "3DS, 3DS XL or 2DS: less memory and a slower processor"),
    "💻 PC": ("0B74C4", "On the computer, with Azahar"),
    "💻 Windows": ("4A9BDD", "Resume for PC on Windows"),
    "💻 Linux": ("F2B134", "Resume for PC on Linux"),
    "🗄️ Server": ("7C5CC4", "One's own server"),
    "📋 Report": ("C46A0A", "Sent by the program, with its log"),
    "💡 Idea": ("7DC242", "Something new"),
}


def labels(title, body):
    """Which ones it gets. Nothing is guessed: only what the programs and the form write."""
    body = (body or "").replace("\r\n", "\n")
    out = set()
    sent = re.match(r"Report: ((?:Resume |\d)[^\n]{1,120})$", title)
    if sent and body.startswith(f"**{sent[1]}**"):
        out.add("📋 Report")
        about = re.sub(r"^(\d+\.\d+\.\d+) PC,", r"Resume PC \1,", sent[1])  # as PC 0.1.5 writes it
        m = re.fullmatch(r"Resume (PC )?\d+\.\d+\.\d+, (.+)", about)
        if m and m[1]: where = "PC, Windows" if m[2].startswith("Windows") else "PC, Linux"
        else: where = m[2] if m else ""
    else:
        m = re.search(r"^### Where does it happen\?\n\n([^\n]+)$", body, re.M)
        where = m[1].strip() if m else ""
        if re.search(r"^### What would you like\?$", body, re.M): out.add("💡 Idea")
    if where.startswith("PC"):
        out |= {"💻 PC"} | {l for l in ("💻 Windows", "💻 Linux") if l[2:] in where}
    elif where.startswith("My own server"): out.add("🗄️ Server")
    elif re.fullmatch(r"New (3DS|3DS XL|2DS XL)", where): out |= {"🎮 3DS", "🎮 New 3DS"}
    elif re.fullmatch(r"(3DS|3DS XL|2DS)", where): out |= {"🎮 3DS", "🎮 Old 3DS"}
    elif where.startswith("All my consoles"): out.add("🎮 3DS")
    return sorted(out)


def gh(*args, **q):
    r = subprocess.run(["gh", *args], input=json.dumps(q) if q else None, capture_output=True, text=True, check=True)
    return r.stdout


def put(issue, have):
    new = labels(issue["title"], issue["body"])
    for l in new:
        if l not in have:
            gh("label", "create", l, "--force", "--color", ALL[l][0], "--description", ALL[l][1])
            have.add(l)
    if new: gh("api", f"repos/{os.environ['GITHUB_REPOSITORY']}/issues/{issue['number']}/labels", "--input", "-", labels=new)
    print(f"#{issue['number']}: {', '.join(new) or 'nothing'}")


def main(which):
    repo = os.environ["GITHUB_REPOSITORY"]
    have = {l["name"] for l in json.loads(gh("label", "list", "--limit", "200", "--json", "name"))}
    if which != "all": return put(json.loads(gh("api", f"repos/{repo}/issues/{int(which)}")), have)
    for i in json.loads(gh("issue", "list", "--state", "all", "--limit", "500", "--json", "number,title,body,labels")):
        if not i["labels"]: put(i, have)


def test():
    sent = lambda about, title=None: labels(f"Report: {title or about}", f"**{about}**\n\nSent from the console. Luma plugins: none.")
    form = lambda where: labels("It fails", f"### Where does it happen?\r\n\r\n{where}\r\n\r\n### What happens?\r\n\r\nIt stops")
    for got, want in (
        (sent("Resume 0.5.5, New 2DS XL"), ["🎮 3DS", "🎮 New 3DS", "📋 Report"]), (sent("Resume 0.5.4, 2DS"), ["🎮 3DS", "🎮 Old 3DS", "📋 Report"]),
        (sent("Resume PC 0.5.7, Windows 11 24H2 (26100)"), ["💻 PC", "💻 Windows", "📋 Report"]), (sent("Resume PC 0.5.7, Ubuntu 24.04.5 LTS"), ["💻 Linux", "💻 PC", "📋 Report"]),
        (sent("0.1.5 PC, Windows 10 22H2 (19045)"), ["💻 PC", "💻 Windows", "📋 Report"]), (sent("Resume 0.5.5, ???"), ["📋 Report"]), (sent("Resume 0.5.5, 3DS", "another thing"), []),
        (form("New 3DS XL"), ["🎮 3DS", "🎮 New 3DS"]), (form("PC (Windows)"), ["💻 PC", "💻 Windows"]), (form("PC (Linux or Steam Deck)"), ["💻 Linux", "💻 PC"]),
        (form("My own server"), ["🗄️ Server"]), (form("All my consoles"), ["🎮 3DS"]), (form("$(id)"), []),
        (labels("An idea", "### What would you like?\n\nMore"), ["💡 Idea"]), (labels("Hello", None), []), (labels("Windows PC 3DS", "text"), []),
    ): assert got == want, (got, want)
    here = os.path.dirname(os.path.abspath(__file__))
    options = re.findall(r"^        - (.+)$", open(f"{here}/ISSUE_TEMPLATE/problem.yml").read(), re.M)
    assert len(options) == 10 and all(form(o) for o in options), options
    print("labels: OK")


if __name__ == "__main__": test() if sys.argv[1:] == ["test"] else main(sys.argv[1])
