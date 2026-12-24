import { AlertTriangle, X } from "lucide-react";

export default function Notice({ message, onDismiss }) {
  if (!message) return null;
  return (
    <div className="notice" role="alert">
      <AlertTriangle size={17} /><span>{message}</span>
      <button type="button" onClick={onDismiss} aria-label="Dismiss message"><X size={15} /></button>
    </div>
  );
}
