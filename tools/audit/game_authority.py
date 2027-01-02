"""Interactive offline organizer console. No USB, radio or automatic enrollment."""
import argparse
import json
from pathlib import Path
import sys

import protect_backup
from data_update import _save_backup
from game_assignment import hex_field
from service_center import game_vault as vault
from service_center.game_grant import BITS


def confirm(action):
    if not sys.stdin.isatty() or input(f"Для подтверждения введите {action} > ") != action:
        raise ValueError("Отменено")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("database", type=Path)
    commands = parser.add_subparsers(dest="action", required=True)
    for action in ("init", "status", "public", "issue", "revoke", "export", "backup", "restore", "rekey"):
        cmd = commands.add_parser(action)
        if action in ("issue", "revoke", "backup", "restore", "export", "public", "rekey"):
            cmd.add_argument("--head", required=True, help="Сохранённая ранее контрольная точка")
        if action in ("public", "export", "backup", "restore"):
            cmd.add_argument("file", type=Path)
        if action in ("issue", "revoke"):
            cmd.add_argument("--node", required=True)
            cmd.add_argument("--fingerprint", required=True)
        if action == "issue":
            cmd.add_argument("--rank", required=True)
            cmd.add_argument("--group", required=True)
            cmd.add_argument("--expires", required=True, type=int)
            cmd.add_argument("--permission", choices=list(BITS), action="append", default=[])
        if action == "export":
            cmd.add_argument("--serial", required=True, type=int)
    args = parser.parse_args()
    action = args.action
    try:
        if action == "init":
            print("Утрата ключа без копии исключит выдачу и отзыв назначений этой игры.")
            confirm(action)
            head = vault.initialize(args.database, protect_backup._prompt(True))
        elif action == "restore":
            print("Восстановление только в новую базу. Не используйте две рабочие копии одной игры.")
            confirm(action)
            with args.file.open("rb") as stream:
                copy = stream.read(vault.LIMIT + 1)
            head = vault.restore(args.database, copy, protect_backup._prompt(False),
                                 args.head, protect_backup._prompt(True))
        else:
            secret = protect_backup._prompt(False)
            status, public, history = vault.inspect(args.database, secret)
            print(json.dumps(status))
            if action == "status":
                for grant, _ in history:
                    print(json.dumps(dict(serial=grant.serial, issued=grant.issued, revoke=grant.revoke,
                                          expires=grant.expires, permissions=grant.permissions)))
                return 0
            if args.head != status["head"]:
                raise ValueError("Неверная контрольная точка")
            if action in ("public", "export", "backup"):
                if action == "public":
                    data = public
                elif action == "backup":
                    confirm(action)
                    data = vault.backup(args.database, secret, args.head, protect_backup._prompt(True))
                else:
                    confirm(action)
                    vault.export_current(args.database, secret, args.head, args.serial,
                                         lambda packet: _save_backup(args.file, packet))
                    return 0
                _save_backup(args.file, data)
                return 0
            if action == "rekey":
                confirm(action)
                head = vault.change_phrase(args.database, secret, args.head, protect_backup._prompt(True))
            else:
                node = int.from_bytes(hex_field(args.node, 4), "big")
                fp = hex_field(args.fingerprint, 32)
                fields = {} if action == "revoke" else dict(rank=args.rank, group=args.group,
                            permissions=tuple(args.permission), expires=args.expires)
                print(json.dumps(dict(action=action, node=args.node, fingerprint=args.fingerprint, **fields)))
                confirm(action)
                head, _ = vault.record(args.database, secret, args.head, node=node, fingerprint=fp,
                                       revoke=action == "revoke", **fields)
        print("Сохраните контрольную точку отдельно и обновите резервную копию.")
        print(json.dumps(dict(head=head)))
        return 0
    except (Exception, KeyboardInterrupt):
        parser.exit(1, "Операция не подтверждена. Проверьте состояние через status перед повтором.\n")


if __name__ == "__main__":
    raise SystemExit(main())
