// JSX gets no exemption: `cond && <X/>` is a logical run and a ternary is a
// ternary. A render callback is its own function with its own score.

type PanelProps = { readonly items: readonly string[]; readonly open: boolean };

export function Panel({ items, open }: PanelProps) { // cc: 3
  return (
    <div>
      {open && <span>open</span>}
      {items.length > 0 ? (
        <ul>
          {items.map((item) => ( // cc: 0
            <li key={item}>{item}</li>
          ))}
        </ul>
      ) : (
        <p>empty</p>
      )}
      {open ? "a" : "b"}
    </div>
  );
}

export function Rows({ items, open }: PanelProps) { // cc: 1
  return (
    <ul>
      {open ? ( // +1
        items.map((item) => ( // cc: 0
          <Row key={item} label={item} />
        ))
      ) : null}
    </ul>
  );
}

function Row({ label }: { readonly label: string }) { // cc: 1
  return <li>{label.length > 3 ? label : label.toUpperCase()}</li>; // +1
}
