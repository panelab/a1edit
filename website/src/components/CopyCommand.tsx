import { useState } from "react";

// A command with a Copy button; the button appears once JavaScript runs.
export function CopyCommand({ cmd, className = "" }: { cmd: string; className?: string }) {
  const [copied, setCopied] = useState(false);
  const copy = () => {
    navigator.clipboard?.writeText(cmd).then(() => {
      setCopied(true);
      setTimeout(() => setCopied(false), 1500);
    });
  };
  return (
    <div className={`copy-cmd ${className}`}>
      <code className="select-all">{cmd}</code>
      <button type="button" className="btn btn-ghost btn-sm" onClick={copy} aria-live="polite">
        {copied ? "Copied" : "Copy"}
      </button>
    </div>
  );
}
