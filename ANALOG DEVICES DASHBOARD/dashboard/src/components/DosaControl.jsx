import { ArrowRight, CookingPot } from "lucide-react";

export default function DosaControl({ quantity, onQuantityChange, disabled, selectionDisabled, mode, onStart }) {
  return (
    <section className="control-module dosa-module">
      <div className="module-heading">
        <span className="module-icon dosa-icon"><CookingPot size={19} /></span>
        <div>
          <h3>Make Dosa</h3>
          <p>Select the number of dosas to make</p>
        </div>
        <span className="step-count">STEP 02</span>
      </div>
      <div className="quantity-row" role="group" aria-label="Dosa quantity">
        <span className="quantity-label">QUANTITY</span>
        {[1, 2, 3].map((number) => (
          <button
            aria-pressed={quantity === number}
            className={`quantity-button ${quantity === number ? "selected" : ""}`}
            disabled={selectionDisabled}
            key={number}
            onClick={() => onQuantityChange(number)}
            type="button"
          >
            <span className="quantity-dosa-art" aria-hidden="true">
              {Array.from({ length: number }, (_, index) => <i key={index} />)}
            </span>
            <span className="quantity-option-label">{number}<small>{number === 1 ? "DOSA" : "DOSAS"}</small></span>
          </button>
        ))}
      </div>
      <button
        className="start-button"
        type="button"
        disabled={disabled}
        onClick={onStart}
      >
        <span className="start-play">▶</span>
        Start Dosa <span className="start-command">(DOSA)</span>
        <ArrowRight className="start-arrow" size={18} />
      </button>
      <p className="quantity-note">Selected quantity: <strong>{quantity} {quantity === 1 ? "dosa" : "dosas"}</strong></p>
      {mode === "serial" && (
        <p className="quantity-integration-note" role="status">
          The selected count is sent to the controller as DOSA {quantity}.
        </p>
      )}
    </section>
  );
}
