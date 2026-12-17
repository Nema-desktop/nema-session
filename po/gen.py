#!/usr/bin/env python3
"""Maintainer helper: regenerate po/nema-session.pot from the sources and
merge po/ar.po translations. (Normal builds only need msgfmt.)"""
import re, glob, sys, os
os.chdir(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))

def extract():
    found = []
    for f in sorted(glob.glob('src/*.c') + glob.glob('src/backends/*.c')):
        s = open(f, encoding='utf-8').read()
        for m in re.finditer(r'\b(?:_|N_)\(\s*((?:"(?:[^"\\]|\\.)*"\s*)+)\)', s):
            t = ''.join(re.findall(r'"((?:[^"\\]|\\.)*)"', m.group(1)))
            if t not in [x[0] for x in found]:
                found.append((t, f))
    return found

AR = {
 r'  - \"%s\" (pid %u): %s\n': r'  - ‏«%s» (العملية %u): %s\n',
 r'Screen lockers for %s (%s session), in the order they are tried:\n': r'أدوات قفل الشاشة لبيئة %s (جلسة %s) بترتيب المحاولة:\n',
 'no working screen locker found': 'لم يتم العثور على أداة قفل شاشة تعمل',
 'no screen locker is available': 'لا توجد أداة قفل شاشة متاحة',
 r'Warning: no screen locker was detected; asked %s to lock the session. This only works if a locker listens for it.\n': r'تحذير: لم يتم اكتشاف أداة قفل شاشة؛ تم طلب القفل من %s. لن ينجح ذلك إلا إذا كانت هناك أداة قفل تستمع لهذا الطلب.\n',
 r'Cannot close all applications: %s\n': r'تعذر إغلاق جميع التطبيقات: %s\n',
 r'Nothing was closed forcibly. Save your work and close them, or use --force.\n': r'لم يتم إغلاق أي شيء بالقوة. احفظ عملك وأغلق التطبيقات، أو استخدم --force.\n',
 r'--force: asking the remaining applications to terminate (SIGTERM); unsaved work may be lost.\n': r'--force: يتم طلب إنهاء التطبيقات المتبقية (SIGTERM)؛ قد يضيع العمل غير المحفوظ.\n',
 "SIGKILL can destroy unsaved data. Type 'yes' to confirm:": "قد يؤدي SIGKILL إلى فقدان البيانات غير المحفوظة. اكتب «نعم» للتأكيد:",
 "SIGKILL needs explicit confirmation (type 'yes' or pass --yes)": "يتطلب SIGKILL تأكيداً صريحاً (اكتب «نعم» أو استخدم --yes)",
 'cannot determine the session to end': 'تعذر تحديد الجلسة المطلوب إنهاؤها',
 'Show what would be done, change nothing': 'عرض ما سيتم تنفيذه دون تغيير أي شيء',
 'Continue although applications or inhibitors block (apps get SIGTERM)': 'المتابعة رغم وجود تطبيقات أو موانع (تتلقى التطبيقات SIGTERM)',
 'With --force: SIGKILL leftovers (needs explicit confirmation)': 'مع --force: إنهاء المتبقي بـ SIGKILL (يتطلب تأكيداً صريحاً)',
 'Answer yes to confirmations': 'الإجابة بنعم على طلبات التأكيد',
 'Do not close applications before exiting': 'عدم إغلاق التطبيقات قبل الخروج',
 'Ignore desktop-specific interfaces': 'تجاهل واجهات بيئة سطح المكتب الخاصة',
 'Seconds to wait for applications to close': 'عدد الثواني لانتظار إغلاق التطبيقات',
 'Backend: auto, logind, consolekit, fallback': 'الواجهة الخلفية: auto أو logind أو consolekit أو fallback',
 'Target session id (default: current)': 'معرّف الجلسة المستهدفة (الافتراضي: الحالية)',
 'start: command to run as the session shell': 'start: الأمر الذي يعمل كواجهة الجلسة',
 'lock: list the detected screen lockers': 'lock: عرض أدوات قفل الشاشة المكتشفة',
 'Also write the log to FILE': 'كتابة السجل أيضاً في الملف FILE',
 'Also log to syslog': 'كتابة السجل أيضاً في syslog',
 'Verbose output': 'إخراج مفصّل',
 'Print the version': 'عرض الإصدار',
 r'Desktop: %s (%s, source: %s)\n': r'سطح المكتب: %s (%s، المصدر: %s)\n',
 'verified': 'تم التحقق',
 'not verified': 'لم يتم التحقق',
 r'Native session manager: %s\n': r'مدير الجلسة الأصلي: %s\n',
 'yes': 'نعم',
 'no': 'لا',
 r'Session type: %s\n': r'نوع الجلسة: %s\n',
 r'Session: %s\n': r'الجلسة: %s\n',
 '(unknown)': '(غير معروف)',
 r'Backend: %s\n': r'الواجهة الخلفية: %s\n',
 ' (blocked by applications)': ' (محجوب بواسطة تطبيقات)',
 r'Daemon: %s\n': r'الخدمة الخلفية: %s\n',
 'running': 'تعمل',
 'not running': 'لا تعمل',
 'COMMAND': 'الأمر',
 r'Restored %d application(s)\n': r'تمت استعادة %d تطبيق\n',
 r"nema-session: unknown command '%s'\n": r"nema-session: أمر غير معروف '%s'\n",
 'failed': 'فشل',
 '%s is not permitted or not supported on this system (backend: %s)': 'الإجراء %s غير مسموح أو غير مدعوم في هذا النظام (الواجهة الخلفية: %s)',
 r'These applications ask not to %s:\n': r'هذه التطبيقات تطلب عدم تنفيذ الإجراء %s:\n',
 'blocked by running applications (use --force to try anyway)': 'محجوب بواسطة تطبيقات قيد التشغيل (استخدم --force للمحاولة رغم ذلك)',
 r'Cannot list sessions: %s\n': r'تعذر عرض الجلسات: %s\n',
 'SESSION': 'الجلسة', 'UID': 'المعرّف', 'USER': 'المستخدم', 'SEAT': 'المقعد',
 'no D-Bus session bus and dbus-run-session is not available': 'لا يوجد ناقل جلسة D-Bus، والأداة dbus-run-session غير متوفرة',
 'no session shell configured: use --exec or set Exec= in nema-session.conf': 'لم يتم تحديد واجهة الجلسة: استخدم --exec أو اضبط Exec= في nema-session.conf',

 'no way to ask windows to close gracefully on this %s session (install wmctrl for X11, use sway, i3 or Hyprland, or provide a window helper: see the README)': 'لا توجد طريقة لطلب إغلاق النوافذ بسلام في جلسة %s (ثبّت wmctrl لجلسات X11، أو استخدم sway أو i3 أو Hyprland، أو وفّر مساعد نوافذ: راجع README)',
 'cannot read the window list from %s: %s': 'تعذرت قراءة قائمة النوافذ من %s: %s',
 '%u window(s) are still open: %s (an application may be asking to save its work)': 'ما زالت %u نافذة مفتوحة: %s (قد يسأل أحد التطبيقات عن حفظ عمله)',
 'Run the action after a delay (90s, 10m, 1h30m); see also: cancel': 'تنفيذ الإجراء بعد مهلة (90s أو 10m أو 1h30m)؛ انظر أيضاً: cancel',
 'lock: do nothing while something inhibits idle locking': 'lock: عدم القفل ما دام هناك ما يمنع القفل عند الخمول',
 r'Scheduled: %s\n': r'مجدول: %s\n',
 r'Generic Linux session manager.\n\nCommands: logout reboot shutdown suspend hibernate lock switch-user cancel\n          status detect sessions apps save-state restore start daemon': r'مدير جلسات Linux عام ومستقل.\n\nالأوامر: logout reboot shutdown suspend hibernate lock switch-user cancel\n          status detect sessions apps save-state restore start daemon',
 r'nema-session: --in needs a delay such as 90s, 10m or 1h30m and one of: logout reboot shutdown suspend hibernate lock switch-user\n': r'nema-session: يحتاج الخيار --in إلى مهلة مثل 90s أو 10m أو 1h30m مع أحد الأوامر: logout reboot shutdown suspend hibernate lock switch-user\n',
 'Scheduled action cancelled.': 'تم إلغاء الإجراء المجدول.',
 'Nothing was scheduled.': 'لا يوجد إجراء مجدول.',
 r'The previously scheduled action was replaced.\n': r'تم استبدال الإجراء المجدول سابقاً.\n',
 'could not start the timer process': 'تعذر تشغيل عملية المؤقت',
 r'%s scheduled in %s. Cancel with: nema-session cancel\n': r'تمت جدولة %s بعد %s. للإلغاء: nema-session cancel\n',
 'switching user is not supported by this display manager': 'تبديل المستخدم غير مدعوم في مدير الدخول هذا',
}

def esc_check(s): return s

found = extract()
missing = [t for t, _ in found if t not in AR]
extra = [t for t in AR if t not in [x[0] for x in found]]
if missing: print('MISSING AR:', *missing, sep='\n  '); sys.exit(1)
if extra: print('UNUSED AR:', *extra, sep='\n  '); sys.exit(1)

hdr = '''msgid ""
msgstr ""
"Project-Id-Version: nema-session 0.3.0\\n"
"Report-Msgid-Bugs-To: \\n"
"MIME-Version: 1.0\\n"
"Content-Type: text/plain; charset=UTF-8\\n"
"Content-Transfer-Encoding: 8bit\\n"
%s
'''
def block(t, f, tr):
    fmt = '#, c-format\n' if '%' in t else ''
    return '#: %s\n%smsgid "%s"\nmsgstr "%s"\n\n' % (f, fmt, t, tr)

open('po/nema-session.pot', 'w', encoding='utf-8').write(
    hdr % '' + '\n' + ''.join(block(t, f, '') for t, f in found))
open('po/ar.po', 'w', encoding='utf-8').write(
    hdr % ('"Language: ar\\n"\n"Plural-Forms: nplurals=6; plural=n==0 ? 0 : n==1 ? 1 : n==2 ? 2 : n%100>=3 && n%100<=10 ? 3 : n%100>=11 ? 4 : 5;\\n"') + '\n' +
    ''.join(block(t, f, AR[t]) for t, f in found))
open('po/LINGUAS', 'w').write('ar\n')
print(len(found), 'strings written')
